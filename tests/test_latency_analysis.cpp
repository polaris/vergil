#include "latency_analysis.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <random>

using Catch::Approx;

namespace {

// A recording of `seconds` with noise in the background and the burst
// beginning at `position`, which may lie between two samples.
std::vector<float> record(unsigned int streamRate, unsigned int rate, double seconds, double position, float level, float noise) {
    std::mt19937 rng{42};
    std::normal_distribution<float> background{0.0f, noise};
    std::vector<float> samples(static_cast<std::size_t>(seconds * rate));
    for (float& sample : samples) {
        sample = background(rng);
    }
    // Ideal interpolation of the burst, independent of the code under test.
    const auto burst = streamBurst(streamRate);
    const double cutoff = std::min(1.0, static_cast<double>(rate) / streamRate) * 0.9;
    const double ratio = static_cast<double>(streamRate) / rate;
    for (std::size_t n = 0; n < samples.size(); ++n) {
        const double x = (static_cast<double>(n) - position) * ratio;    // in stream samples
        if (x < -100.0 || x > static_cast<double>(burst.size()) + 100.0) {
            continue;
        }
        double sum = 0.0;
        for (std::size_t k = 0; k < burst.size(); ++k) {
            const double d = (x - static_cast<double>(k)) * cutoff;
            const double sinc = std::abs(d) < 1e-9 ? 1.0 : std::sin(3.14159265358979 * d) / (3.14159265358979 * d);
            sum += burst[k] / 32768.0 * sinc * cutoff;
        }
        samples[n] += level * static_cast<float>(sum);
    }
    return samples;
}

}  // namespace

TEST_CASE("a burst is found to a fraction of a sample, at any pair of rates", "[latency]") {
    for (const auto& [streamRate, rate] : {std::pair{48000u, 48000u}, std::pair{44100u, 48000u}, std::pair{48000u, 44100u}}) {
        CAPTURE(streamRate, rate);
        const double position = 12345.37;
        const auto samples = record(streamRate, rate, 1.0, position, 0.5f, 0.001f);
        const auto match = findBurst(samples, 5000.0, 25000.0, burstTemplate(streamRate, rate));
        REQUIRE(match.has_value());
        REQUIRE(match->position == Approx(position).margin(0.1));
        REQUIRE(match->clarity > 20.0);
    }
}

TEST_CASE("a quiet, inverted burst in noise is still found", "[latency]") {
    // 10 dB below the background, sample by sample.
    const auto samples = record(48000, 48000, 1.0, 20000.0, -0.05f, 0.02f);
    const auto match = findBurst(samples, 15000.0, 30000.0, burstTemplate(48000, 48000));
    REQUIRE(match.has_value());
    REQUIRE(match->position == Approx(20000.0).margin(0.6));
}

TEST_CASE("noise alone is not mistaken for a burst", "[latency]") {
    const auto samples = record(48000, 48000, 1.0, 0.0, 0.0f, 0.1f);
    REQUIRE_FALSE(findBurst(samples, 5000.0, 30000.0, burstTemplate(48000, 48000)).has_value());
}

TEST_CASE("a window outside the recording finds nothing", "[latency]") {
    const auto samples = record(48000, 48000, 0.5, 10000.0, 0.5f, 0.001f);
    const auto burst = burstTemplate(48000, 48000);
    REQUIRE_FALSE(findBurst(samples, -100.0, 12000.0, burst).has_value());
    REQUIRE_FALSE(findBurst(samples, 5000.0, 24000.0, burst).has_value());
}

TEST_CASE("the sample clock averages out callback jitter", "[latency]") {
    std::mt19937 rng{1};
    std::uniform_real_distribution<double> jitter{-0.001, 0.001};
    Recording recording{.sampleRate = 48000.0, .samples = {}, .blocks = {}};
    const double period = 1.0 / 48003.0;
    for (std::size_t n = 1; n <= 2000; ++n) {
        const std::size_t end = n * 240;
        recording.blocks.push_back({.end = end, .time = 5000.0 + static_cast<double>(end) * period + jitter(rng)});
    }
    const auto clock = fitSampleClock(recording);
    REQUIRE(clock.has_value());
    REQUIRE(clock->timeOf(240000.0) == Approx(5000.0 + 240000.0 * period).margin(30e-6).epsilon(0.0));
    REQUIRE(clock->positionOf(clock->timeOf(1234.5)) == Approx(1234.5).margin(1e-3));
    recording.blocks.resize(1);
    REQUIRE_FALSE(fitSampleClock(recording).has_value());
}

TEST_CASE("the sample clock ignores callbacks that ran far too late", "[latency]") {
    std::mt19937 rng{1};
    std::uniform_real_distribution<double> jitter{-0.0002, 0.0002};
    Recording recording{.sampleRate = 48000.0, .samples = {}, .blocks = {}};
    for (std::size_t n = 1; n <= 2000; ++n) {
        const double due = static_cast<double>(n) * 0.005;
        // Two stalls of 300 ms, both early on, where they tilt the line most.
        const double held = due > 1.0 && due < 1.3 ? 1.3 : due > 2.0 && due < 2.3 ? 2.3 : due;
        recording.blocks.push_back({.end = n * 240, .time = held + jitter(rng)});
    }
    const auto clock = fitSampleClock(recording);
    REQUIRE(clock.has_value());
    REQUIRE(clock->timeOf(48000.0) == Approx(1.0).margin(50e-6).epsilon(0.0));
    REQUIRE(clock->timeOf(432000.0) == Approx(9.0).margin(50e-6).epsilon(0.0));
}

TEST_CASE("the beginning of a burst is found in a packet", "[latency]") {
    const auto burst = streamBurst(48000);
    const auto packet = [&burst](std::ptrdiff_t start) {
        std::vector<std::int16_t> samples(240 * 2, 0);
        for (std::ptrdiff_t i = 0; i < 240; ++i) {
            if (i >= start && i - start < static_cast<std::ptrdiff_t>(burst.size())) {
                samples[static_cast<std::size_t>(i) * 2] = samples[static_cast<std::size_t>(i) * 2 + 1] = burst[static_cast<std::size_t>(i - start)];
            }
        }
        return samples;
    };
    REQUIRE(findBurstStart(packet(0), 2, burst) == 0u);
    REQUIRE(findBurstStart(packet(100), 2, burst) == 100u);
    REQUIRE_FALSE(findBurstStart(packet(236), 2, burst).has_value());   // too little of it to be sure
    REQUIRE_FALSE(findBurstStart(packet(-240), 2, burst).has_value());  // its second packet
    REQUIRE_FALSE(findBurstStart(packet(1000), 2, burst).has_value());  // silence
}

TEST_CASE("the median takes the middle", "[latency]") {
    REQUIRE(median({3.0, 1.0, 2.0}) == 2.0);
    REQUIRE(median({4.0, 1.0, 2.0, 3.0}) == 2.5);
    REQUIRE(median({}) == 0.0);
}
