#include "fec.h"
#include "stream_assembler.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <vector>

using namespace std::chrono_literals;
using namespace streaming;
using Datagram = std::vector<std::uint8_t>;

namespace {

constexpr std::uint32_t kFrames = 240;
constexpr StreamFormat kFormat{.sampleRate = 48000, .channels = 2};

std::uint64_t stampOf(std::uint32_t seq) { return 7'000'000'123ull + seq * 5'000'011ull; }

// Noise that depends on the packet and the sample, so a wrong repair shows.
std::int16_t sampleOf(std::uint32_t seq, std::size_t i) {
    return static_cast<std::int16_t>((seq * 2654435761u + static_cast<std::uint32_t>(i) * 40503u) >> 16 | 1u);
}

Datagram audio(std::uint32_t seq, std::uint32_t session = 1) {
    std::uint8_t header[kAudioPacketHeaderBytes];
    encodeAudioPacketHeader({.format = kFormat, .session = session, .seq = seq, .frames = kFrames, .t = stampOf(seq)}, header);
    Datagram out(sizeof header + kFrames * kFormat.bytesPerFrame());
    std::memcpy(out.data(), header, sizeof header);
    for (std::size_t i = 0; i < kFrames * kFormat.channels; ++i) {
        const std::int16_t sample = sampleOf(seq, i);
        std::memcpy(out.data() + sizeof header + i * sizeof sample, &sample, sizeof sample);
    }
    return out;
}

// What a sender puts on the wire for packets [first, first + count).
std::vector<Datagram> wire(FecConfig config, std::uint32_t first, std::uint32_t count) {
    FecEncoder encoder{config};
    std::vector<Datagram> out;
    for (std::uint32_t seq = first; seq < first + count; ++seq) {
        out.push_back(audio(seq));
        if (const auto parity = encoder.add(out.back()); !parity.empty()) {
            out.emplace_back(parity.begin(), parity.end());
        }
    }
    return out;
}

AudioPacketHeader headerOf(const Datagram& datagram) {
    const auto header = decodeAudioPacketHeader(datagram.data(), datagram.size());
    REQUIRE(header.has_value());
    return *header;
}

struct Receiver {
    Receiver() {
        REQUIRE(ring->init(kFormat.bytesPerFrame()));
    }

    void receive(const Datagram& datagram) {
        if (headerOf(datagram).type == PacketType::Audio) {
            now += 5ms;
        }
        assembler.onDatagram(datagram, now, std::nullopt);
        for (NetReport report; reports->pop(report); ) {
            stamps.push_back(report.t);
        }
        std::vector<std::int16_t> packet(kFrames * kFormat.channels);
        while (ring->read(packet.data(), kFrames) == kFrames) {
            played.push_back(packet);
        }
    }

    // Position i holds packet `first + i`: exactly, or as silence.
    std::size_t checkPlayed(std::uint32_t first) const {
        std::size_t silent = 0;
        for (std::size_t p = 0; p < played.size(); ++p) {
            if (played[p] == std::vector<std::int16_t>(kFrames * kFormat.channels, 0)) {
                ++silent;
                continue;
            }
            for (std::size_t i = 0; i < played[p].size(); ++i) {
                if (played[p][i] != sampleOf(first + static_cast<std::uint32_t>(p), i)) {
                    FAIL("packet " << p << " sample " << i << " is wrong");
                }
            }
        }
        return silent;
    }

    std::unique_ptr<StreamRing> ring = std::make_unique<StreamRing>();
    std::unique_ptr<ReportQueue> reports = std::make_unique<ReportQueue>();
    ReceiveStats stats;
    StreamAssembler::Clock::time_point now{1h};
    StreamAssembler assembler{*ring, *reports, stats, {.format = kFormat, .lowWaterFrames = 0}, {}};
    std::vector<std::vector<std::int16_t>> played;
    std::vector<double> stamps;
};

constexpr std::uint32_t kFirst = 100 + StreamAssembler::kWarmupPackets;

// Sends packets 100 on through the encoder and loses those `lose` names, by
// sequence number after the warm-up and type.
Receiver transmit(FecConfig config, std::uint32_t count, const std::function<bool(const AudioPacketHeader&)>& lose) {
    Receiver receiver;
    for (const Datagram& datagram : wire(config, 100, StreamAssembler::kWarmupPackets + count)) {
        const AudioPacketHeader header = headerOf(datagram);
        if (header.seq >= kFirst && lose(header)) {
            continue;
        }
        receiver.receive(datagram);
    }
    return receiver;
}

bool isAudio(const AudioPacketHeader& header, std::initializer_list<std::uint32_t> offsets) {
    for (const std::uint32_t offset : offsets) {
        if (header.type == PacketType::Audio && header.seq == kFirst + offset) {
            return true;
        }
    }
    return false;
}

constexpr FecConfig kFec{.group = 4, .stride = 2};

}  // namespace

TEST_CASE("parity follows the first packet of the next round and names its group", "[fec]") {
    const auto packets = wire(kFec, 100, 11);
    REQUIRE(packets.size() == 13);
    // 0..8, parity of 0 2 4 6, 9, parity of 1 3 5 7, 10
    const AudioPacketHeader a = headerOf(packets[9]);
    REQUIRE(a.type == PacketType::Parity);
    REQUIRE(a.seq == 100);
    REQUIRE(a.group == 4);
    REQUIRE(a.stride == 2);
    REQUIRE(a.frames == kFrames);
    REQUIRE(a.format == kFormat);
    REQUIRE(a.t == (stampOf(100) ^ stampOf(102) ^ stampOf(104) ^ stampOf(106)));
    REQUIRE(headerOf(packets[10]).seq == 109);
    REQUIRE(headerOf(packets[11]).seq == 101);
    REQUIRE(headerOf(packets[11]).type == PacketType::Parity);
}

TEST_CASE("no parity without a group size", "[fec]") {
    REQUIRE(wire({.group = 0, .stride = 1}, 0, 50).size() == 50);
}

TEST_CASE("no parity for a group the sender dropped a packet from", "[fec]") {
    FecEncoder encoder{{.group = 2, .stride = 1}};
    std::vector<std::uint32_t> groups;
    for (const std::uint32_t seq : {0u, 1u, 2u, /* 3 dropped */ 4u, 5u, 6u}) {
        const auto parity = encoder.add(audio(seq));
        if (!parity.empty()) {
            groups.push_back(headerOf({parity.begin(), parity.end()}).seq);
        }
    }
    REQUIRE(groups == std::vector<std::uint32_t>{0, 4});
}

TEST_CASE("a new session starts new groups", "[fec]") {
    FecEncoder encoder{{.group = 2, .stride = 1}};
    (void)encoder.add(audio(0, 1));
    (void)encoder.add(audio(1, 1));
    REQUIRE(encoder.add(audio(2, 2)).empty());      // must not mix the sessions
    REQUIRE(encoder.add(audio(3, 2)).empty());
    REQUIRE_FALSE(encoder.add(audio(4, 2)).empty());
}

TEST_CASE("any single loss is repaired, stamp included", "[fec]") {
    for (std::uint32_t offset = 0; offset < 8; ++offset) {
        CAPTURE(offset);
        const Receiver r = transmit(kFec, 40, [&](const auto& h) { return isAudio(h, {8 + offset}); });
        REQUIRE(r.checkPlayed(kFirst) == 0);
        REQUIRE(r.stats.recoveredPackets == 1);
        REQUIRE(r.stats.lostPackets == 0);
        REQUIRE(r.played.size() == 40);
        REQUIRE(r.stamps.size() == 40);
        REQUIRE(r.stamps[8 + offset] == static_cast<double>(stampOf(kFirst + 8 + offset)) * 1e-9);
    }
}

TEST_CASE("a burst as long as the stride is repaired wherever it falls", "[fec]") {
    for (std::uint32_t offset = 8; offset < 16; ++offset) {
        CAPTURE(offset);
        const Receiver r = transmit(kFec, 40, [&](const auto& h) { return isAudio(h, {offset, offset + 1}); });
        REQUIRE(r.checkPlayed(kFirst) == 0);
        REQUIRE(r.stats.recoveredPackets == 2);
    }
}

TEST_CASE("two losses in one group stay lost, but only they", "[fec]") {
    // The encoder starts at 100, so rounds of 8 begin at 100, 108, 116: group 116 118 120 122.
    const Receiver r = transmit(kFec, 40, [](const auto& h) { return h.type == PacketType::Audio && (h.seq == 116 || h.seq == 120); });
    REQUIRE(r.checkPlayed(kFirst) == 2);
    REQUIRE(r.stats.lostPackets == 2);
    REQUIRE(r.stats.recoveredPackets == 0);
    REQUIRE(r.played.size() == 40);
}

TEST_CASE("lost parity alone costs nothing", "[fec]") {
    const Receiver r = transmit(kFec, 40, [](const auto& h) { return h.type == PacketType::Parity; });
    REQUIRE(r.checkPlayed(kFirst) == 0);
    REQUIRE(r.stats.lostPackets == 0);
    REQUIRE(r.played.size() == 40);
}

TEST_CASE("a late packet lets waiting parity repair another", "[fec]") {
    // 116 is lost; 118, of the same group, arrives only after the parity.
    Receiver r;
    Datagram delayed;
    for (const Datagram& datagram : wire(kFec, 100, StreamAssembler::kWarmupPackets + 40)) {
        const AudioPacketHeader h = headerOf(datagram);
        if (h.type == PacketType::Audio && h.seq == 116) {
            continue;
        }
        if (h.type == PacketType::Audio && h.seq == 118) {
            delayed = datagram;
            continue;
        }
        r.receive(datagram);
        if (h.type == PacketType::Parity && h.seq == 116) {
            r.receive(delayed);
        }
    }
    REQUIRE(r.checkPlayed(kFirst) == 0);
    REQUIRE(r.stats.recoveredPackets == 1);
    REQUIRE(r.stats.lostPackets == 0);
}

TEST_CASE("parity with impossible parameters is refused", "[fec]") {
    Receiver r;
    for (const Datagram& datagram : wire(kFec, 100, StreamAssembler::kWarmupPackets + 1)) {
        r.receive(datagram);
    }
    for (const auto& [group, stride] : {std::pair{0, 1}, std::pair{1, 1}, std::pair{4, 0}, std::pair{255, 255}}) {
        std::uint8_t header[kAudioPacketHeaderBytes];
        encodeAudioPacketHeader({.type = PacketType::Parity, .format = kFormat, .session = 1, .seq = kFirst, .frames = kFrames,
                                 .group = static_cast<std::uint8_t>(group), .stride = static_cast<std::uint8_t>(stride)}, header);
        Datagram bad(sizeof header + kFrames * kFormat.bytesPerFrame());
        std::memcpy(bad.data(), header, sizeof header);
        const std::uint64_t before = r.stats.badHeaders;
        r.receive(bad);
        REQUIRE(r.stats.badHeaders == before + 1);
    }
}

TEST_CASE("under random loss everything is played right or as silence, in its place", "[fec]") {
    std::uint64_t sent = 0, dropped = 0, silent = 0;
    for (unsigned int seed = 1; seed <= 20; ++seed) {
        CAPTURE(seed);
        std::mt19937 rng{seed};
        std::bernoulli_distribution lose{0.03};
        const Receiver r = transmit(kFec, 1000, [&](const AudioPacketHeader& h) {
            // The end arrives, so nothing is left waiting.
            const bool lost = h.seq < kFirst + 980 && lose(rng);
            dropped += lost && h.type == PacketType::Audio;
            return lost;
        });
        REQUIRE(r.played.size() == 1000);
        const std::size_t holes = r.checkPlayed(kFirst);
        REQUIRE(holes == r.stats.lostPackets);
        REQUIRE(r.stats.resyncs == 0);
        sent += 1000;
        silent += holes;
    }
    // About 3 % go missing; parity brings back most of them.
    REQUIRE(dropped > sent / 50);
    REQUIRE(silent < dropped / 5);
}
