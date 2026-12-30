#include "gain.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstdlib>
#include <vector>

namespace {

constexpr unsigned int kRate = 48000;
constexpr std::size_t kRampFrames = 960;    // 20 ms

std::vector<std::int16_t> process(Gain& gain, std::int16_t value, std::size_t frames, std::size_t channels = 1) {
    std::vector<std::int16_t> samples(frames * channels, value);
    gain.apply(samples.data(), frames, channels);
    return samples;
}

}  // namespace

TEST_CASE("full volume leaves samples untouched", "[gain]") {
    Gain gain;
    gain.configure(kRate);
    for (const std::int16_t value : {std::int16_t{-32768}, std::int16_t{-1}, std::int16_t{32767}}) {
        REQUIRE(process(gain, value, 3) == std::vector<std::int16_t>(3, value));
    }
}

TEST_CASE("half the volume is an eighth of the amplitude", "[gain]") {
    Gain gain{50};
    gain.configure(kRate);
    REQUIRE(process(gain, 8000, 4) == std::vector<std::int16_t>(4, 1000));      // no ramp at the start
}

TEST_CASE("a change ramps without a jump and arrives", "[gain]") {
    Gain gain;
    gain.configure(kRate);
    gain.setMuted(true);
    const auto fading = process(gain, 32000, kRampFrames + 1);
    int previous = 32000;
    for (const std::int16_t sample : fading) {
        REQUIRE(sample <= previous);
        REQUIRE(previous - sample <= 32000 / static_cast<int>(kRampFrames) + 1);
        previous = sample;
    }
    REQUIRE(fading.back() == 0);
    REQUIRE(process(gain, 32000, 10) == std::vector<std::int16_t>(10, 0));

    // Unmuting returns to the volume that was set, bit by bit.
    gain.setMuted(false);
    (void)process(gain, 32000, kRampFrames + 1);
    REQUIRE(process(gain, -12345, 2) == std::vector<std::int16_t>(2, -12345));
}

TEST_CASE("all channels of a frame get the same gain", "[gain]") {
    Gain gain;
    gain.configure(kRate);
    gain.setVolume(0);
    const auto samples = process(gain, 20000, 500, 2);
    for (std::size_t i = 0; i < samples.size(); i += 2) {
        REQUIRE(samples[i] == samples[i + 1]);
    }
}

TEST_CASE("mute and volume are independent", "[gain]") {
    Gain gain{30};
    gain.setMuted(true);
    gain.setVolume(70);
    REQUIRE(gain.muted());
    REQUIRE(gain.volume() == 70);
    gain.setVolume(1000);
    REQUIRE(gain.volume() == 100);
}
