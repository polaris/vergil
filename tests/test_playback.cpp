#include "playback.h"
#include "stream_assembler.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <vector>

using namespace std::chrono_literals;

// A receiver from the datagram to the speaker, in simulated time: the real
// StreamAssembler and the real Playback, with a sender on one side and an audio
// device on the other. Every sample carries the time it was captured at, so the
// tests see on the output what is heard when, and need not trust the rate loop's
// own idea of its error.
namespace {

using Clock = Playback::Clock;

constexpr std::uint32_t kFrames = 240;      // per packet and per callback
constexpr double kRate = 48000.0;
constexpr double kPeriod = kFrames / kRate;
constexpr streaming::StreamFormat kFormat{.sampleRate = 48000, .channels = 2};
constexpr double kInTime = 0.005;           // seconds; closer than this, the loop steers

Clock::time_point at(double seconds) {
    return Clock::time_point{1h} + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
}

// A slow ramp: 8 frames per step, so 10 s fit into 16 bits.
constexpr double kFramesPerStep = 8.0;
constexpr double kRampStart = -32000.0;

std::int16_t sampleAt(double captured) {
    return static_cast<std::int16_t>(std::lrint(kRampStart + captured * kRate / kFramesPerStep));
}

double capturedAt(std::int16_t sample) {
    return (sample - kRampStart) * kFramesPerStep / kRate;
}

struct Rig {
    explicit Rig(double latencySeconds)
    : latency{latencySeconds}
    , ring{std::make_unique<StreamRing>()}
    , reports{std::make_unique<ReportQueue>()}
    , assembler{*ring, *reports, received, {.format = kFormat, .lowWaterFrames = 4 * kFrames}, at(0.0)}
    , playback{*ring, *reports, played, gain, nullptr} {
        REQUIRE(ring->init(kFormat.bytesPerFrame()));
        playback.configure({.stream = kFormat, .deviceRate = 48000, .framesPerCallback = kFrames, .origin = at(0.0)});
    }

    // Packets arrive and the device calls back, until `end`.
    void run(double end) {
        while (std::min(nextPacket, nextCallback) < end) {
            if (nextPacket <= nextCallback) {
                receivePacket();
            } else {
                callBack(nextCallback, nextCallback);
                nextCallback += kPeriod;
            }
        }
    }

    // The device does not call back for so long. Real devices then have played
    // silence, and go on from there. One with a large buffer has not: it calls
    // for all it has missed at once.
    enum class After { GoesOn, CatchesUp };
    void stall(double seconds, After after) {
        const double wake = nextCallback + seconds;
        while (nextPacket < wake) {
            receivePacket();
        }
        if (after == After::CatchesUp) {
            for (; nextCallback <= wake; nextCallback += kPeriod) {
                callBack(nextCallback, wake);
            }
        } else {
            nextCallback = wake;
        }
    }

    // The same as run() on a host that stops again and again, for up to
    // `longest` seconds. The callbacks due meanwhile run when it goes on.
    void runBusy(double end, double longest, unsigned seed) {
        std::mt19937 rng{seed};
        std::exponential_distribution<double> pause{1.0 / 0.25};
        std::uniform_real_distribution<double> length{0.0, longest};
        while (nextCallback < end) {
            run(nextCallback + pause(rng));
            stall(length(rng), After::CatchesUp);
        }
    }

    // A new session, whose sequence numbers and packets start anew.
    void restartSender(double pause) {
        ++session;
        seq = 5000;
        nextPacket += pause;
    }

    // Sound that was heard at another time than its own, in seconds.
    [[nodiscard]] double misplaced() const {
        return kPeriod * static_cast<double>(std::count_if(heard.begin(), heard.end(), [](const Block& block) {
            return !block.silent && std::abs(block.late) > kInTime;
        }));
    }

    // How far from its time a sound was heard at most, in seconds.
    [[nodiscard]] double furthestOff() const {
        double furthest = 0.0;
        for (const Block& block : heard) {
            furthest = std::max(furthest, std::abs(block.late));
        }
        return furthest;
    }

    // The first time from which on every block is heard, and in time.
    [[nodiscard]] double settledAt() const {
        double since = std::numeric_limits<double>::infinity();
        for (const Block& block : heard) {
            if (block.silent || std::abs(block.late) > kInTime) {
                since = std::numeric_limits<double>::infinity();
            } else {
                since = std::min(since, block.at);
            }
        }
        return since;
    }

    double latency;
    double clockKnownAt = 0.0;      // until then there is no clock mapping
    ReceiveStats received;
    PlaybackStats played;

private:
    struct Block {
        double at = 0.0;            // when its first frame is heard
        bool silent = false;
        double late = 0.0;          // against the time it should be heard, if not silent
    };

    void receivePacket() {
        const auto stamp = std::chrono::duration_cast<std::chrono::nanoseconds>(at(nextPacket + latency).time_since_epoch());
        std::uint8_t header[streaming::kAudioPacketHeaderBytes];
        streaming::encodeAudioPacketHeader({.format = kFormat, .session = session, .seq = seq++, .frames = kFrames,
                                            .t = static_cast<std::uint64_t>(stamp.count())}, header);
        std::vector<std::int16_t> samples;
        for (std::uint32_t i = 0; i < kFrames; ++i) {
            samples.insert(samples.end(), kFormat.channels, sampleAt(nextPacket + i / kRate));
        }
        std::vector<std::uint8_t> datagram(sizeof header + kFrames * kFormat.bytesPerFrame());
        std::memcpy(datagram.data(), header, sizeof header);
        std::memcpy(datagram.data() + sizeof header, samples.data(), kFrames * kFormat.bytesPerFrame());
        assembler.onDatagram(datagram, at(nextPacket), std::nullopt);
        nextPacket += kPeriod;
    }

    // `due` is when the device plays the block, `now` when it asks for it.
    void callBack(double due, double now) {
        // One host, one clock: local time is master time.
        const ClockMapping same{.localRef = 0.0, .masterRef = 0.0, .skew = 0.0, .generation = 1};
        std::vector<std::int16_t> out(kFrames * kFormat.channels);
        playback.play(out.data(), kFrames, at(now), now >= clockKnownAt ? std::optional{same} : std::nullopt);

        // Not the first frames: at a start they still fade in from silence.
        const bool silent = std::all_of(out.begin(), out.end(), [](std::int16_t sample) { return sample == 0; });
        double late = 0.0;
        for (const std::uint32_t frame : {kFrames / 2, kFrames - 1}) {
            const double off = due + frame / kRate - (capturedAt(out[frame * kFormat.channels]) + latency);
            if (!silent && std::abs(off) > std::abs(late)) {
                late = off;
            }
        }
        heard.push_back({due, silent, late});
    }

    std::unique_ptr<StreamRing> ring;
    std::unique_ptr<ReportQueue> reports;
    Gain gain;
    StreamAssembler assembler;
    Playback playback;

    std::uint32_t session = 1;
    std::uint32_t seq = 100;
    double nextPacket = 0.001;
    double nextCallback = 0.002;
    std::vector<Block> heard;
};

using After = Rig::After;

// The first packets are left out (StreamAssembler::kWarmupPackets).
constexpr double kWarmup = StreamAssembler::kWarmupPackets * kPeriod;

}  // namespace

TEST_CASE("sound is heard at its presentation time from the start", "[playback]") {
    const double latency = GENERATE(0.02, 0.1, 0.4);
    CAPTURE(latency);
    Rig rig{latency};
    rig.run(3.0);
    REQUIRE(rig.misplaced() == 0.0);
    REQUIRE(rig.settledAt() < kWarmup + latency + 0.02);
}

TEST_CASE("playback starts as soon as the clock is known", "[playback]") {
    Rig rig{0.1};
    rig.clockKnownAt = 1.5;     // the ring would have been full long before
    rig.run(3.0);
    REQUIRE(rig.received.ringDrops == 0);
    REQUIRE(rig.misplaced() == 0.0);
    REQUIRE(rig.settledAt() < 1.5 + 0.02);
}

TEST_CASE("callbacks held up by a busy host play what they would have played", "[playback]") {
    const double stall = GENERATE(0.03, 0.1, 0.3);
    CAPTURE(stall);
    Rig rig{0.1};
    rig.run(2.0);
    rig.stall(stall, After::CatchesUp);
    rig.run(4.0);
    REQUIRE(rig.misplaced() == 0.0);
    REQUIRE(rig.settledAt() < kWarmup + 0.1 + 0.02);
}

TEST_CASE("a host that is busy from the start keeps sound in time", "[playback]") {
    const unsigned seed = GENERATE(range(1u, 11u));
    CAPTURE(seed);
    Rig rig{0.3};
    rig.runBusy(6.0, 0.1, seed);
    rig.run(9.5);
    REQUIRE(rig.played.underrunFrames == 0);
    REQUIRE(rig.furthestOff() < 1.5e-3);
}

TEST_CASE("after a gap in the device sound returns to its presentation time", "[playback]") {
    const double latency = GENERATE(0.1, 0.4);
    const double gap = GENERATE(0.03, 0.1, 0.3, 0.6, 1.2);
    CAPTURE(latency, gap);
    Rig rig{latency};
    rig.run(2.0);
    rig.stall(gap, After::GoesOn);
    const double wake = 2.0 + gap;
    rig.run(wake + 2.0);

    // Until the filter has noticed, a little sound comes late.
    REQUIRE(rig.misplaced() < TimeFilter::kSteadySeconds + 3 * kPeriod);
    // If the ring had room for the gap, the frames due are there. Otherwise the
    // next ones to be due arrive now.
    const bool kept = (latency + gap) * kRate < kRingFrames;
    REQUIRE(rig.settledAt() < wake + TimeFilter::kSteadySeconds + 0.02 + (kept ? 0.0 : latency));
}

TEST_CASE("a device that is slow to start joins in time", "[playback]") {
    // The first callback fills the device's buffer. The next one comes when the
    // device really runs: a PulseAudio null sink takes up to two seconds.
    const double latency = GENERATE(0.1, 0.4);
    const double gap = GENERATE(0.3, 0.8, 1.2, 2.0);
    CAPTURE(latency, gap);
    Rig rig{latency};
    rig.clockKnownAt = 1.05;
    rig.run(0.003);
    rig.stall(gap, After::GoesOn);
    rig.run(gap + 3.0);
    REQUIRE(rig.misplaced() == 0.0);
    REQUIRE(rig.settledAt() < std::max(gap, rig.clockKnownAt) + TimeFilter::kSteadySeconds + 0.02 + latency);
}

TEST_CASE("what is left of an old stream is not played by the new one's times", "[playback]") {
    const double latency = GENERATE(0.1, 0.3, 0.55);
    CAPTURE(latency);
    Rig rig{latency};
    rig.run(2.0);
    rig.restartSender(0.02);
    rig.run(4.0);
    REQUIRE(rig.misplaced() == 0.0);
    // The new session is accepted once the old one has been silent for a while.
    const double accepted = 2.0 + std::chrono::duration<double>(StreamAssembler::kSessionHold).count();
    REQUIRE(rig.settledAt() < accepted + latency + 0.02);
}
