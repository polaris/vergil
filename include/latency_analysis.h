#ifndef LATENCY_ANALYSIS_H
#define LATENCY_ANALYSIS_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// Finds the test signal's noise bursts (test_signal.h) in a recording, and in
// the stream itself. The numbers behind vergil-calibrate, without any I/O.

// A mono recording and when its parts were handed over by the audio driver.
struct Recording {
    struct Block {
        std::size_t end = 0;    // samples recorded once this callback had run
        double time = 0.0;      // when it ran, seconds of local time
    };

    double sampleRate = 0.0;    // nominal
    std::vector<float> samples;
    std::vector<Block> blocks;
};

// Local time as a straight line over the sample position. Callback times
// jitter, but the device's clock does not: a line through all of them is far
// more precise than any single one.
struct SampleClock {
    double origin = 0.0;        // local time of sample 0
    double period = 0.0;        // seconds per sample

    [[nodiscard]] double timeOf(double position) const noexcept { return origin + position * period; }
    [[nodiscard]] double positionOf(double time) const noexcept { return (time - origin) / period; }
};

// Callbacks that ran far too late are left out. Nothing with fewer than two.
[[nodiscard]] std::optional<SampleClock> fitSampleClock(const Recording& recording);

// The burst as the stream carries it, one channel.
[[nodiscard]] std::vector<std::int16_t> streamBurst(unsigned int streamRate);

// Where in a packet the burst begins: the frame index. Nothing if it does not
// begin in it, or too close to its end to be sure.
[[nodiscard]] std::optional<std::size_t> findBurstStart(std::span<const std::int16_t> interleaved, std::size_t channels,
                                                        std::span<const std::int16_t> burst);

// The burst as a recording at another sample rate sees it.
struct BurstTemplate {
    std::vector<float> samples;
    double lead = 0.0;          // samples of silence before the burst begins
};
[[nodiscard]] BurstTemplate burstTemplate(unsigned int streamRate, unsigned int recordingRate);

struct BurstMatch {
    double position = 0.0;      // of the burst's beginning, in samples, with a fraction
    double clarity = 0.0;       // correlation peak over its average level
};

// Noise alone reaches 4 to 5 somewhere in a window of half a second. Beyond 6
// is a chance of less than one in ten thousand.
inline constexpr double kMinClarity = 6.0;

// The best match for a burst that begins between samples `from` and `to`.
// Nothing if the recording does not cover that, or no match stands out.
[[nodiscard]] std::optional<BurstMatch> findBurst(const std::vector<float>& samples, double from, double to,
                                                  const BurstTemplate& burst);

[[nodiscard]] double median(std::vector<double> values);

#endif  // LATENCY_ANALYSIS_H
