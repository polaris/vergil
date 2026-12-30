#include "stream_assembler.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

using Catch::Approx;
using namespace std::chrono_literals;
using Clock = StreamAssembler::Clock;

namespace {

constexpr std::uint32_t kFrames = 240;
constexpr std::size_t kChannels = 2;
constexpr std::size_t kBytesPerFrame = kChannels * sizeof(std::int16_t);
constexpr std::uint32_t kSession = 7;
constexpr std::uint32_t kFirst = 1000;      // the first packet after the warm-up
constexpr auto kPeriod = 5ms;
constexpr streaming::StreamFormat kFormat{.sampleRate = 48000, .channels = kChannels};

std::uint64_t stampOf(std::uint32_t seq) {
    return 1'000'000'000ull + static_cast<std::uint64_t>(seq) * 5'000'000ull;
}

// Every sample of packet `seq` holds the low bits of its number, never 0.
std::int16_t valueOf(std::uint32_t seq) {
    return static_cast<std::int16_t>(1 + seq % 30000);
}

std::vector<std::uint8_t> datagram(std::uint32_t seq, std::uint32_t session = kSession,
                                   streaming::StreamFormat format = kFormat) {
    std::uint8_t header[streaming::kAudioPacketHeaderBytes];
    streaming::encodeAudioPacketHeader(
        {.format = format, .session = session, .seq = seq, .frames = kFrames, .t = stampOf(seq)}, header);
    const std::vector<std::int16_t> samples(kFrames * format.channels, valueOf(seq));
    std::vector<std::uint8_t> out(sizeof header + kFrames * format.bytesPerFrame());
    std::memcpy(out.data(), header, sizeof header);
    std::memcpy(out.data() + sizeof header, samples.data(), kFrames * format.bytesPerFrame());
    return out;
}

struct Rig {
    explicit Rig(std::size_t lowWaterFrames = 0)
    : ring{std::make_unique<StreamRing>()}
    , reports{std::make_unique<ReportQueue>()}
    , assembler{*ring, *reports, stats,
                {.format = kFormat, .lowWaterFrames = lowWaterFrames},
                Clock::time_point{}} {
        REQUIRE(ring->init(kBytesPerFrame));
        for (std::uint32_t i = 0; i < StreamAssembler::kWarmupPackets; ++i) {
            send(kFirst - StreamAssembler::kWarmupPackets + i);
        }
        REQUIRE(ring->writePosition() == 0);
    }

    void sendRaw(const std::vector<std::uint8_t>& bytes, Clock::duration after = kPeriod) {
        now += after;
        assembler.onDatagram(bytes, now, std::nullopt);
    }

    void send(std::uint32_t seq) { sendRaw(datagram(seq)); }

    void send(std::initializer_list<std::uint32_t> offsets) {
        for (const std::uint32_t offset : offsets) {
            send(kFirst + offset);
        }
    }

    // What the ring holds, one value per packet; 0 is silence. Checks that
    // each packet is uniform, so nothing got mixed.
    std::vector<int> played() {
        std::vector<int> out;
        std::vector<std::int16_t> packet(kFrames * kChannels);
        while (ring->read(packet.data(), kFrames) == kFrames) {
            for (const std::int16_t sample : packet) {
                REQUIRE(sample == packet.front());
            }
            out.push_back(packet.front());
        }
        return out;
    }

    std::vector<NetReport> drainReports() {
        std::vector<NetReport> out;
        for (NetReport report; reports->pop(report); ) {
            out.push_back(report);
        }
        return out;
    }

    std::unique_ptr<StreamRing> ring;
    std::unique_ptr<ReportQueue> reports;
    ReceiveStats stats;
    StreamAssembler assembler;
    Clock::time_point now{1h};
};

std::vector<int> values(std::initializer_list<int> offsets) {   // -1: silence
    std::vector<int> out;
    for (const int offset : offsets) {
        out.push_back(offset < 0 ? 0 : valueOf(kFirst + static_cast<std::uint32_t>(offset)));
    }
    return out;
}

}  // namespace

TEST_CASE("packets in order go straight to the ring", "[assembler]") {
    Rig rig;
    rig.send({0, 1, 2});
    REQUIRE(rig.played() == values({0, 1, 2}));

    const auto reports = rig.drainReports();
    REQUIRE(reports.size() == 3);
    REQUIRE(reports[0].restart);            // the first one starts the timeline
    REQUIRE_FALSE(reports[1].restart);
    REQUIRE(reports[2].k == 2 * kFrames);
    REQUIRE(reports[2].t == Approx(static_cast<double>(stampOf(kFirst + 2)) * 1e-9));
    REQUIRE(rig.stats.discontinuities == 0);
}

// Each used to look like a gap of four billion packets, and restarted the timeline.
TEST_CASE("swapped packets are put back in order", "[assembler]") {
    Rig rig;
    rig.send({0, 2, 1, 3});
    REQUIRE(rig.played() == values({0, 1, 2, 3}));
    REQUIRE(rig.stats.reordered == 1);
    REQUIRE(rig.stats.lostPackets == 0);
    REQUIRE(rig.stats.resyncs == 0);

    const auto reports = rig.drainReports();
    REQUIRE(reports.size() == 4);
    for (std::size_t i = 1; i < reports.size(); ++i) {
        REQUIRE_FALSE(reports[i].restart);
        REQUIRE(reports[i].k == i * kFrames);
    }
}

TEST_CASE("duplicates are dropped, delivered or still held", "[assembler]") {
    Rig rig;
    rig.send({0, 0, 2, 2, 1, 3, 1});
    REQUIRE(rig.played() == values({0, 1, 2, 3}));
    REQUIRE(rig.stats.duplicates == 3);
    REQUIRE(rig.stats.resyncs == 0);
}

TEST_CASE("a missing packet becomes silence once patience runs out", "[assembler]") {
    Rig rig;
    rig.send({0, 2, 3, 4, 5});
    REQUIRE(rig.played() == values({0}));       // enough have overtaken 1, but only for 15 ms

    rig.send({6});                              // 20 ms
    REQUIRE(rig.played() == values({-1, 2, 3, 4, 5, 6}));
    REQUIRE(rig.stats.lostPackets == 1);
    REQUIRE(rig.stats.lostFrames == kFrames);
    REQUIRE(rig.stats.discontinuities == 1);

    // The silence keeps the positions right, so the timeline runs on.
    const auto reports = rig.drainReports();
    REQUIRE(reports.size() == 6);
    REQUIRE(reports[1].k == 2 * kFrames);
    REQUIRE_FALSE(reports[1].restart);

    rig.send({1, 7});                           // turns up after all: too late
    REQUIRE(rig.stats.latePackets == 1);
    REQUIRE(rig.played() == values({7}));
}

TEST_CASE("a burst does not exhaust the patience", "[assembler]") {
    Rig rig;
    rig.send({0});
    for (std::uint32_t offset = 2; offset < 14; ++offset) {
        rig.sendRaw(datagram(kFirst + offset), 100us);
    }
    REQUIRE(rig.played() == values({0}));
    rig.sendRaw(datagram(kFirst + 1), 100us);
    REQUIRE(rig.played() == values({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13}));
    REQUIRE(rig.stats.lostPackets == 0);
}

TEST_CASE("a ring about to run dry does not wait", "[assembler]") {
    Rig rig{10 * kFrames};
    rig.send({0, 2});
    REQUIRE(rig.played() == values({0, -1, 2}));
    REQUIRE(rig.stats.lostPackets == 1);
}

TEST_CASE("one burst of losses counts as one discontinuity", "[assembler]") {
    Rig rig;
    rig.send({0, 4, 5, 6, 7, 8});
    REQUIRE(rig.played() == values({0, -1, -1, -1, 4, 5, 6, 7, 8}));
    REQUIRE(rig.stats.lostPackets == 3);
    REQUIRE(rig.stats.discontinuities == 1);
}

TEST_CASE("a gap beyond the window starts the timeline over", "[assembler]") {
    Rig rig;
    rig.send({0, 1});
    rig.send({1 + StreamAssembler::kWindow + 1, 1 + StreamAssembler::kWindow + 2});
    REQUIRE(rig.stats.resyncs == 1);
    REQUIRE(rig.stats.lostPackets == 0);
    const auto reports = rig.drainReports();
    REQUIRE(reports.size() == 4);
    REQUIRE(reports[2].restart);
    REQUIRE(reports[2].k == 2 * kFrames);
    REQUIRE_FALSE(reports[3].restart);
}

TEST_CASE("sequence numbers may wrap", "[assembler]") {
    Rig rig;
    rig.now += 1s;                              // a new session, right before the wrap
    for (const std::uint32_t seq : {0xFFFFFFFEu, 0u, 0xFFFFFFFFu, 1u}) {
        rig.sendRaw(datagram(seq, kSession + 1));
    }
    REQUIRE(rig.played() == std::vector<int>{valueOf(0xFFFFFFFEu), valueOf(0xFFFFFFFFu), valueOf(0), valueOf(1)});
    REQUIRE(rig.stats.resyncs == 0);
}

TEST_CASE("a second sender is ignored while the first is heard", "[assembler]") {
    Rig rig;
    rig.send({0});
    rig.sendRaw(datagram(5, kSession + 1));
    rig.send({1});
    REQUIRE(rig.played() == values({0, 1}));
    REQUIRE(rig.stats.foreignPackets == 1);
    REQUIRE(rig.stats.sessionChanges == 0);
}

TEST_CASE("a restarted sender starts a new timeline", "[assembler]") {
    Rig rig;
    rig.send({0, 1});
    rig.sendRaw(datagram(0, kSession + 1), 1s);
    rig.sendRaw(datagram(1, kSession + 1));
    REQUIRE(rig.played() == std::vector<int>{valueOf(kFirst), valueOf(kFirst + 1), valueOf(0), valueOf(1)});
    REQUIRE(rig.stats.sessionChanges == 1);
    REQUIRE(rig.stats.foreignPackets == 0);
    const auto reports = rig.drainReports();
    REQUIRE(reports[2].restart);
}

TEST_CASE("malformed datagrams are counted and leave the stream alone", "[assembler]") {
    Rig rig;
    rig.send({0});
    rig.sendRaw({1, 2, 3});
    auto wrongMagic = datagram(kFirst + 1);
    wrongMagic[0] = 'X';
    rig.sendRaw(wrongMagic);
    auto tooShort = datagram(kFirst + 1);
    tooShort.pop_back();
    rig.sendRaw(tooShort);
    rig.send({1});
    REQUIRE(rig.played() == values({0, 1}));
    REQUIRE(rig.stats.runtPackets == 1);
    REQUIRE(rig.stats.badHeaders == 1);
    REQUIRE(rig.stats.sizeMismatches == 1);
}

TEST_CASE("a full ring restarts the timeline with the next packet it takes", "[assembler]") {
    Rig rig;
    const std::uint32_t fits = kRingFrames / kFrames;
    for (std::uint32_t i = 0; i <= fits; ++i) {
        rig.send(kFirst + i);
    }
    REQUIRE(rig.stats.ringDrops == 1);
    (void)rig.drainReports();
    (void)rig.played();
    rig.send(kFirst + fits + 1);
    const auto reports = rig.drainReports();
    REQUIRE(reports.size() == 1);
    REQUIRE(reports[0].restart);
}

TEST_CASE("the sender's rate is followed through losses and reordering", "[assembler]") {
    Rig rig;
    for (std::uint32_t i = 0; i < 4000; i += 2) {
        if (i % 100 == 0) {             // lost: only the odd one arrives, on time
            rig.now += kPeriod;
            rig.send(kFirst + i + 1);
        } else {
            rig.send(kFirst + i);
            rig.send(kFirst + i + 1);
        }
        (void)rig.played();
        (void)rig.drainReports();
    }
    const auto snapshot = rig.assembler.takeSnapshot();
    REQUIRE(snapshot.senderRate == Approx(48000.0).epsilon(1e-6));
    REQUIRE(snapshot.framesPerPacket == kFrames);
}

TEST_CASE("a network that is slower for a while does not disturb the sender's rate", "[assembler]") {
    Rig rig;
    Clock::time_point sent = rig.now;
    std::uint32_t seq = kFirst;
    const auto send = [&](std::uint32_t packets, Clock::duration delay) {
        for (; packets > 0; --packets) {
            sent += 4'999'500ns;        // a sender that runs 100 ppm fast
            // No packet overtakes the ones before it.
            rig.sendRaw(datagram(seq++), std::max(Clock::duration::zero(), sent + delay - rig.now));
            (void)rig.played();
            (void)rig.drainReports();
        }
    };
    const auto rate = [&] { return rig.assembler.takeSnapshot().senderRate; };
    // Those that catch up count, once they are nearly in time again.
    const auto expected = Approx(48004.8).epsilon(3e-5);
    send(4000, 0ms);
    REQUIRE(rate() == expected);
    send(40, 30ms);                     // for 200 ms
    REQUIRE(rate() == expected);
    send(40, 0ms);
    REQUIRE(rate() == expected);
}

TEST_CASE("the lead is the time left until presentation", "[assembler]") {
    Rig rig;
    const ClockMapping mapping{.localRef = 0.0, .masterRef = 0.0, .skew = 0.0, .generation = 1};
    const auto due = std::chrono::nanoseconds{static_cast<std::int64_t>(stampOf(kFirst))};
    // Presentation times lie about 6 s after the epoch, the rig's clock an hour: use its own.
    rig.assembler.onDatagram(datagram(kFirst), Clock::time_point{due - 80ms}, mapping);
    const auto window = rig.assembler.takeSnapshot().window;
    REQUIRE(window.leads == 1);
    REQUIRE(window.minLead == Approx(0.080));
}

TEST_CASE("a new format is flagged, not played", "[assembler]") {
    Rig rig;
    rig.send({0});
    REQUIRE_FALSE(rig.assembler.takeSnapshot().formatChanged);

    // Another sender's format is none of our business.
    constexpr streaming::StreamFormat kMono{.sampleRate = 44100, .channels = 1};
    rig.sendRaw(datagram(0, kSession + 1, kMono));
    REQUIRE_FALSE(rig.assembler.takeSnapshot().formatChanged);

    // The same sender, restarted with another device.
    rig.sendRaw(datagram(0, kSession + 1, kMono), 1s);
    REQUIRE(rig.assembler.takeSnapshot().formatChanged);
    REQUIRE(rig.played() == values({0}));
}
