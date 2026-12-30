#include "stream_assembler.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "clock_helper.h"
#include "stream_defaults.h"

using streaming::AudioPacketHeader;
using streaming::PacketType;
using streaming::kAudioPacketHeaderBytes;
using streaming::kMaxAudioPayload;

namespace {

// How far `a` lies ahead of `b`; sequence numbers wrap.
[[nodiscard]] std::int32_t distance(std::uint32_t a, std::uint32_t b) noexcept {
    return static_cast<std::int32_t>(a - b);
}

}  // namespace

StreamAssembler::StreamAssembler(StreamRing& ring, ReportQueue& reports, ReceiveStats& stats,
                                 const Config& config, Clock::time_point origin)
: ring_{ring}
, reports_{reports}
, stats_{stats}
, config_{config}
, origin_{origin}
, payloads_(kWindow * kMaxAudioPayload) {
    static_assert(streaming::kMaxFecSpan + 2 < kWindow, "a group has to be remembered until its parity arrives");
    for (Parity& parity : parities_) {
        parity.payload.reserve(kMaxAudioPayload);
    }
}

void StreamAssembler::onDatagram(std::span<const std::uint8_t> datagram, Clock::time_point arrival,
                                 const std::optional<ClockMapping>& mapping) {
    if (datagram.size() < kAudioPacketHeaderBytes) {
        ++stats_.runtPackets;
        return;
    }
    const auto header = streaming::decodeAudioPacketHeader(datagram.data(), datagram.size());
    if (!header) {
        ++stats_.badHeaders;
        return;
    }
    if (!acceptSession(*header, arrival)) {
        ++stats_.foreignPackets;
        return;
    }
    lastArrival_ = arrival;

    // The device and the resampler were set up for another format: the owner
    // sees the flag in the snapshot and starts over.
    if (header->format != config_.format) {
        formatChanged_ = true;
        return;
    }

    if (warmupPackets_ > 0) {
        if (header->type == PacketType::Audio) {
            --warmupPackets_;
            startAt(header->seq + 1);
        }
        return;
    }

    const auto payload = datagram.subspan(kAudioPacketHeaderBytes);
    if (payload.size() != header->frames * config_.format.bytesPerFrame() || payload.size() > kMaxAudioPayload) {
        ++stats_.sizeMismatches;
        stats_.lastMismatchBytes = payload.size();
        stats_.lastMismatchFrames = header->frames;
        return;     // the packet is missing now, and is treated like one that got lost
    }

    if (header->type == PacketType::Parity) {
        onParity(*header, payload);
        repair(arrival);
        release(arrival);
        return;
    }

    const std::int32_t ahead = distance(header->seq, expected_);
    if (ahead < 0) {
        // Its turn has passed. Remembered as delivered: it is a copy.
        ++(has(header->seq) ? stats_.duplicates : stats_.latePackets);
        return;
    }
    if (static_cast<std::uint32_t>(ahead) >= kWindow
        || static_cast<std::size_t>(ahead) * header->frames > ring_.capacity()) {
        // Too much is missing to fill in: start over from here.
        ++stats_.discontinuities;
        ++stats_.resyncs;
        lostTrack();
        startAt(header->seq);
    } else if (has(header->seq)) {
        ++stats_.duplicates;
        return;
    }

    trackTiming(arrival, *header);
    if (distance(header->seq, newest_) > 0) {
        newest_ = header->seq;
    } else {
        ++stats_.reordered;
    }
    hold(*header, payload, arrival);
    repair(arrival);
    release(arrival);

    window_.addFill(ring_.availableRead());
    trackLead(arrival, header->t, mapping);
}

ReceiverSnapshot StreamAssembler::takeSnapshot() noexcept {
    return {
        .stats = stats_,
        .window = std::exchange(window_, {}),
        .senderRate = filter_.ready() ? filter_.rate() : 0.0,
        .framesPerPacket = filter_.framesPerPeriod(),
        .formatChanged = formatChanged_,
    };
}

// One stream at a time: two senders on one group would otherwise tear the
// timeline apart with every packet.
bool StreamAssembler::acceptSession(const AudioPacketHeader& header, Clock::time_point arrival) {
    if (session_ == header.session) {
        return true;
    }
    if (session_) {
        if (arrival - lastArrival_ < kSessionHold) {
            return false;
        }
        // A restarted sender counts from a sequence of its own.
        ++stats_.sessionChanges;
        lostTrack();
    }
    session_ = header.session;
    startAt(header.seq);
    return true;
}

// The next packet to deliver is `seq`, and nothing before it is remembered.
void StreamAssembler::startAt(std::uint32_t seq) {
    for (Held& packet : held_) {
        packet.present = false;
    }
    for (Parity& parity : parities_) {
        parity.pending = false;
    }
    patience_ = kReorderPackets;
    expected_ = seq;
    newest_ = seq - 1;
    concealing_ = false;
}

// The timing starts over, and with it the presentation timeline.
void StreamAssembler::lostTrack() {
    filter_.invalidate();
    restartPending_ = true;
}

bool StreamAssembler::has(std::uint32_t seq) noexcept {
    const Held& packet = slot(seq);
    return packet.present && packet.seq == seq;
}

std::uint8_t* StreamAssembler::payloadOf(std::uint32_t seq) noexcept {
    return payloads_.data() + (seq % kWindow) * kMaxAudioPayload;
}

void StreamAssembler::hold(const AudioPacketHeader& header, std::span<const std::uint8_t> payload,
                           Clock::time_point arrival) {
    slot(header.seq) = {
        .present = true,
        .seq = header.seq,
        .frames = header.frames,
        .t = header.t,
        .bytes = payload.size(),
        .arrival = arrival,
    };
    std::memcpy(payloadOf(header.seq), payload.data(), payload.size());
}

void StreamAssembler::onParity(const AudioPacketHeader& header, std::span<const std::uint8_t> payload) {
    if (!streaming::validFec(header.group, header.stride)) {
        ++stats_.badHeaders;
        return;
    }
    // The parity packet follows the packet `span` after its group's first one.
    // One more packet may overtake it before the first one counts as lost.
    const std::uint32_t span = std::uint32_t{header.group} * header.stride;
    patience_ = std::max(kReorderPackets, span + 2);

    Parity& parity = parities_[nextParity_++ % kParities];
    parity.pending = true;
    parity.header = header;
    parity.payload.assign(payload.begin(), payload.end());
}

void StreamAssembler::repair(Clock::time_point now) {
    for (Parity& parity : parities_) {
        if (parity.pending) {
            repair(parity, now);
        }
    }
}

// Rebuilds the one packet missing from the parity's group, if it is just one
// and still of use. With more missing, the parity stays for when some of them
// arrive late.
void StreamAssembler::repair(Parity& parity, Clock::time_point now) {
    const AudioPacketHeader& header = parity.header;
    const auto member = [&header](std::uint32_t i) { return header.seq + i * header.stride; };

    std::uint32_t missing = 0;
    std::uint32_t lost = 0;
    for (std::uint32_t i = 0; i < header.group; ++i) {
        if (!has(member(i))) {
            ++missing;
            lost = member(i);
        } else if (slot(member(i)).bytes != parity.payload.size()) {
            parity.pending = false;     // not made from these packets
            return;
        }
    }
    const std::int32_t ahead = distance(lost, expected_);
    if (missing == 0 || distance(member(header.group - 1u), expected_) < 0
        || (missing == 1 && (ahead < 0 || static_cast<std::uint32_t>(ahead) >= kWindow))) {
        parity.pending = false;         // nothing left to repair, or too late for it
        return;
    }
    if (missing > 1) {
        return;
    }

    std::uint64_t t = header.t;
    for (std::uint32_t i = 0; i < header.group; ++i) {
        if (const std::uint32_t seq = member(i); seq != lost) {
            t ^= slot(seq).t;
            streaming::xorInto(parity.payload, {payloadOf(seq), slot(seq).bytes});
        }
    }
    AudioPacketHeader rebuilt = header;
    rebuilt.seq = lost;
    rebuilt.t = t;
    hold(rebuilt, parity.payload, now);
    if (distance(lost, newest_) > 0) {
        newest_ = lost;
    }
    parity.pending = false;
    ++stats_.recoveredPackets;
}

// Moves everything into the ring that is in order, and fills in what is not
// worth waiting for any longer.
void StreamAssembler::release(Clock::time_point now) {
    while (distance(newest_, expected_) >= 0) {
        if (has(expected_)) {
            deliver(slot(expected_));
        } else if (outOfPatience(now)) {
            conceal();
        } else {
            return;
        }
        ++expected_;
    }
}

// Whether to stop waiting for the packet at expected_.
bool StreamAssembler::outOfPatience(Clock::time_point now) noexcept {
    if (ring_.availableRead() < config_.lowWaterFrames) {
        return true;
    }
    if (newest_ - expected_ < patience_) {
        return false;
    }
    // Missed since the packet after it arrived; newest_ is held, so there is one.
    std::uint32_t next = expected_ + 1;
    while (!has(next)) {
        ++next;
    }
    return now - slot(next).arrival >= kReorderTime;
}

void StreamAssembler::deliver(const Held& packet) {
    concealing_ = false;
    framesPerPacket_ = packet.frames;

    const std::uint64_t first = ring_.writePosition();
    if (!ring_.write(payloadOf(packet.seq), packet.frames)) {     // whole packet or nothing
        // The positions after a missing packet no longer match the stamps:
        // the timeline has to start over.
        ++stats_.ringDrops;
        restartPending_ = true;
        return;
    }
    // A point on the presentation timeline (see presentation_timeline.h).
    if (reports_.push({static_cast<double>(packet.t) * 1e-9, first, restartPending_})) {
        restartPending_ = false;
    }
}

// Silence for the packet at expected_, as long as the ones around it.
void StreamAssembler::conceal() {
    if (!std::exchange(concealing_, true)) {
        ++stats_.discontinuities;
    }
    ++stats_.lostPackets;
    stats_.lostFrames += framesPerPacket_;
    if (!ring_.writeSilence(framesPerPacket_)) {
        ++stats_.concealFailures;
        restartPending_ = true;         // as for a packet the ring had no room for
    }
}

// Follows the sender's packet clock, for the status line: its rate, and the
// jitter of the arrivals. Only the newest packet says anything about it.
void StreamAssembler::trackTiming(Clock::time_point arrival, const AudioPacketHeader& header) {
    const double t = toSeconds(std::chrono::duration_cast<std::chrono::nanoseconds>(arrival - origin_));

    // Also true for the first packet, when the filter is not configured yet.
    if (header.frames != filter_.framesPerPeriod()) {
        if (filter_.framesPerPeriod() != 0) {
            ++stats_.frameCountChanges;
        }
        framesPerPacket_ = header.frames;
        // A busy network may hold up all packets alike for a while. That is no
        // news about the sender's clock, so wait longer than with a device.
        filter_.configure(streaming::kBandwidth, header.frames, config_.format.sampleRate,
                          streaming::kStartBandwidth, streaming::kStartSeconds, TimeFilter::kLostSeconds);
        lostTrack();
    }
    if (!filter_.ready()) {
        filter_.reset(t);
        return;
    }

    const std::int32_t step = distance(header.seq, newest_);
    if (step <= 0) {
        return;
    }
    if (step > 1) {
        filter_.skip(static_cast<std::uint32_t>(step - 1));
    }
    filter_.update(t);
    window_.addError(filter_.error());
    if (filter_.lost()) {
        filter_.reset(t);
    }
}

// How long before its presentation time the packet arrived, in master time:
// the safety margin L leaves this receiver.
void StreamAssembler::trackLead(Clock::time_point arrival, std::uint64_t stamp,
                                const std::optional<ClockMapping>& mapping) {
    if (!mapping) {
        return;
    }
    const double arrived = localToMaster(toSeconds(sinceEpoch(arrival)), *mapping);
    window_.addLead(static_cast<double>(stamp) * 1e-9 - arrived);
}
