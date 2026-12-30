#include "latency_analysis.h"

#include <algorithm>
#include <cmath>

#include "resampler.h"
#include "test_signal.h"

namespace {

// Least squares around the means, which keeps the numbers small. A block's
// last sample was recorded just before its callback ran.
std::optional<SampleClock> fitLine(const std::vector<Recording::Block>& blocks) {
    if (blocks.size() < 2) {
        return std::nullopt;
    }
    double meanEnd = 0.0, meanTime = 0.0;
    for (const auto& block : blocks) {
        meanEnd += static_cast<double>(block.end) / static_cast<double>(blocks.size());
        meanTime += (block.time - blocks.front().time) / static_cast<double>(blocks.size());
    }
    double covariance = 0.0, variance = 0.0;
    for (const auto& block : blocks) {
        const double end = static_cast<double>(block.end) - meanEnd;
        covariance += end * (block.time - blocks.front().time - meanTime);
        variance += end * end;
    }
    if (variance <= 0.0 || covariance <= 0.0) {
        return std::nullopt;
    }
    const double period = covariance / variance;
    return SampleClock{.origin = blocks.front().time + meanTime - meanEnd * period, .period = period};
}

}  // namespace

std::optional<SampleClock> fitSampleClock(const Recording& recording) {
    // On a busy host some callbacks run far too late and would tilt the line.
    // Fit, leave out what lies far off, and fit again.
    constexpr int kRounds = 5;
    constexpr double kFar = 3.0;            // times the typical distance
    constexpr double kAlwaysNear = 50e-6;   // seconds

    std::vector<Recording::Block> blocks = recording.blocks;
    std::optional<SampleClock> line = fitLine(blocks);
    for (int round = 0; round < kRounds && line; ++round) {
        const auto offset = [&line](const Recording::Block& block) {
            return block.time - line->timeOf(static_cast<double>(block.end));
        };
        std::vector<double> offsets;
        offsets.reserve(blocks.size());
        for (const auto& block : blocks) {
            offsets.push_back(offset(block));
        }
        const double middle = median(offsets);
        for (double& value : offsets) {
            value = std::abs(value - middle);
        }
        const double limit = std::max(kFar * median(offsets), kAlwaysNear);
        std::erase_if(blocks, [&](const Recording::Block& block) { return std::abs(offset(block) - middle) > limit; });
        line = fitLine(blocks);
    }
    return line;
}

std::vector<std::int16_t> streamBurst(unsigned int streamRate) {
    TestSignal signal;
    signal.configure(streamRate, 1);
    std::vector<std::int16_t> burst(signal.burstFrames());
    signal.fill(burst.data(), burst.size());
    return burst;
}

std::optional<std::size_t> findBurstStart(std::span<const std::int16_t> interleaved, std::size_t channels,
                                          std::span<const std::int16_t> burst) {
    constexpr std::size_t kSure = 8;    // samples that have to match
    const std::size_t frames = interleaved.size() / channels;
    for (std::size_t start = 0; start + kSure <= frames; ++start) {
        std::size_t i = 0;
        while (i < burst.size() && start + i < frames && interleaved[(start + i) * channels] == burst[i]) {
            ++i;
        }
        if (i == burst.size() || start + i == frames) {
            return start;
        }
    }
    return std::nullopt;
}

BurstTemplate burstTemplate(unsigned int streamRate, unsigned int recordingRate) {
    // Silence around the burst makes room for the filter's ringing.
    constexpr std::size_t kMargin = 64;
    const std::vector<std::int16_t> burst = streamBurst(streamRate);
    const double ratio = static_cast<double>(streamRate) / recordingRate;

    Resampler resampler;
    resampler.configure(1, ratio);
    const auto frames = static_cast<std::size_t>(static_cast<double>(burst.size() + 2 * kMargin) / ratio);
    std::vector<std::int16_t> in(resampler.inputFor(frames), 0);
    std::copy(burst.begin(), burst.end(), in.begin() + kMargin);
    std::vector<std::int16_t> out(frames);
    resampler.process(in.data(), in.size(), out.data(), out.size());

    BurstTemplate result{.samples = std::vector<float>(out.begin(), out.end()), .lead = kMargin / ratio};
    for (float& sample : result.samples) {
        sample /= 32768.0f;
    }
    return result;
}

std::optional<BurstMatch> findBurst(const std::vector<float>& samples, double from, double to, const BurstTemplate& burst) {
    const double first = std::floor(from - burst.lead);
    const double last = std::ceil(to - burst.lead);
    if (first < 0.0 || last <= first + 2.0 || last + static_cast<double>(burst.samples.size()) > static_cast<double>(samples.size())) {
        return std::nullopt;
    }
    const auto begin = static_cast<std::size_t>(first);
    std::vector<double> correlation(static_cast<std::size_t>(last - first) + 1);
    double energy = 0.0;
    for (std::size_t lag = 0; lag < correlation.size(); ++lag) {
        const float* window = samples.data() + begin + lag;
        double sum = 0.0;
        for (std::size_t i = 0; i < burst.samples.size(); ++i) {
            sum += static_cast<double>(burst.samples[i]) * static_cast<double>(window[i]);
        }
        correlation[lag] = sum;
        energy += sum * sum;
    }

    // By magnitude: a microphone or an amplifier may invert the signal.
    const auto louder = [](double a, double b) { return std::abs(a) < std::abs(b); };
    const auto peak = static_cast<std::size_t>(std::max_element(correlation.begin(), correlation.end(), louder) - correlation.begin());
    const double average = std::sqrt(energy / static_cast<double>(correlation.size()));
    const double clarity = average > 0.0 ? std::abs(correlation[peak]) / average : 0.0;
    if (clarity < kMinClarity || peak == 0 || peak + 1 == correlation.size()) {
        return std::nullopt;
    }

    // The peak lies between samples: through the three highest runs a parabola.
    const double left = std::abs(correlation[peak - 1]);
    const double centre = std::abs(correlation[peak]);
    const double right = std::abs(correlation[peak + 1]);
    const double curve = left - 2.0 * centre + right;
    const double fraction = curve < 0.0 ? 0.5 * (left - right) / curve : 0.0;
    return BurstMatch{
        .position = first + static_cast<double>(peak) + fraction + burst.lead,
        .clarity = clarity,
    };
}

double median(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 1 ? values[middle] : 0.5 * (values[middle - 1] + values[middle]);
}
