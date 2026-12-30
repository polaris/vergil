#include "playback.h"

#include <algorithm>
#include <cstring>

#include "clock_helper.h"
#include "stream_defaults.h"

using streaming::kBandwidth;
using streaming::kStartBandwidth;
using streaming::kStartSeconds;

namespace {

// Further off than this, the receiver re-aligns instead of steering back.
constexpr double kRealignMs = 5.0;

}  // namespace

Playback::Playback(StreamRing& ring, ReportQueue& reports, PlaybackStats& stats, Gain& gain, PlayoutQueue* log)
: ring_{ring}
, reports_{reports}
, stats_{stats}
, gain_{gain}
, log_{log} {
}

void Playback::configure(const Config& config) {
    config_ = config;
    originSeconds_ = toSeconds(sinceEpoch(config.origin));

    const double nominalRatio = static_cast<double>(config.stream.sampleRate) / config.deviceRate;
    resampler_.configure(config.stream.channels, nominalRatio);
    gain_.configure(config.deviceRate);
    loop_.configure({
        .nominalRatio = nominalRatio,
        .deviceRate = static_cast<double>(config.deviceRate),
        .framesPerCallback = config.framesPerCallback,
        .realignFrames = kRealignMs / 1000.0 * config.stream.sampleRate,
    });
}

void Playback::play(std::int16_t* output, ma_uint32 frameCount, Clock::time_point now,
                    const std::optional<ClockMapping>& mapping) {
    const double t = trackDeviceClock(frameCount, now);

    for (NetReport report; reports_.pop(report); ) {
        if (report.restart) {
            // A new timeline: re-align. What is left of the old one has no
            // time on it, and would be heard too early or too late.
            startOver();
            skipTo(report.k);
        }
        timeline_.add(report);
    }

    const auto error = timingError(t, mapping);
    const auto step = loop_.update(t, error, ring_.availableRead(), resampler_.inputFor(frameCount));
    publishLoop();

    if (!error) {
        // Without a clock there is no telling which frame is due. Keep the
        // newest, which cover any latency that fits the ring, and make room:
        // playing can then start as soon as the clock is known.
        const std::size_t fill = ring_.availableRead();
        if (fill > kMaxLatencyFrames) {
            (void)ring_.discard(fill - kMaxLatencyFrames);
        }
    }
    if (step.trim > 0) {
        // Only this thread reads, so the fill can only have grown since.
        (void)ring_.discard(step.trim);
        (step.late ? stats_.lateFrames : stats_.trimmedFrames).fetch_add(step.trim, std::memory_order_relaxed);
    }

    if (!step.play) {
        resampler_.reset();
        stats_.headroom.store(PlaybackStats::kHeadroomUnknown, std::memory_order_relaxed);
        playSilence(output, frameCount);
        return;
    }

    resampler_.setRatio(step.ratio);
    const std::size_t need = resampler_.inputFor(frameCount);
    const std::size_t fill = ring_.availableRead();
    trackHeadroom(static_cast<std::int64_t>(fill) - static_cast<std::int64_t>(need), frameCount);
    if (need > fill) {
        // The ring ran dry: start over. The loop waits until the due frame is
        // in the ring again, which also covers a sender that stopped.
        startOver();
        stats_.underrunFrames.fetch_add(frameCount, std::memory_order_relaxed);
        playSilence(output, frameCount);
        return;
    }

    // Resampled in place: the producer cannot reuse the slots before the commit.
    const Regions in = ring_.acquireRead(need);
    resampler_.process(reinterpret_cast<const std::int16_t*>(in.region1().buf), in.region1().len,
                       reinterpret_cast<const std::int16_t*>(in.region2().buf), in.region2().len,
                       output, frameCount);
    (void)ring_.commitRead(need);
    gain_.apply(output, frameCount, config_.stream.channels);
    log();
}

// Smoothed start time of this callback, in seconds since origin.
double Playback::trackDeviceClock(ma_uint32 frameCount, Clock::time_point now) {
    const double t = toSeconds(std::chrono::duration_cast<std::chrono::nanoseconds>(now - config_.origin));
    // Also true on the first call. miniaudio does not promise a fixed callback
    // size, and the filter assumes one, so it starts over when the size changes.
    if (frameCount != timeFilter_.framesPerPeriod()) {
        timeFilter_.configure(kBandwidth, frameCount, config_.deviceRate, kStartBandwidth, kStartSeconds);
        timeFilter_.reset(t);
        loop_.setFramesPerCallback(frameCount);
    } else {
        timeFilter_.update(t);
        if (timeFilter_.lost()) {
            timeFilter_.reset(t);       // the loop sees the jump as an error, and re-aligns
        }
        stats_.deviceRate.store(timeFilter_.rate(), std::memory_order_relaxed);
    }
    return timeFilter_.time();
}

// The rate loop's error (see rate_loop.h): how far the frame due at the
// speaker when this callback is heard lies ahead of the next frame played,
// in sender frames. Nothing until there is a clock mapping and a timeline.
std::optional<double> Playback::timingError(double tD, const std::optional<ClockMapping>& mapping) {
    // The seqlock read can fail while the clock-sync thread writes; the last
    // mapping is then a fraction of a second old, which is fine.
    if (mapping) {
        if (mapping_ && mapping->generation != mapping_->generation) {
            startOver();        // a fresh estimate may have jumped: re-align to it
            stats_.clockSteps.fetch_add(1, std::memory_order_relaxed);
        }
        mapping_ = mapping;
    }
    if (!mapping_) {
        return std::nullopt;
    }

    heardLocal_ = originSeconds_ + tD + config_.outputLatency;
    heardMaster_ = localToMaster(heardLocal_, *mapping_);
    const auto ahead = timeline_.framesAhead(heardMaster_, ring_.readPosition());
    if (!ahead) {
        return std::nullopt;
    }
    return *ahead + resampler_.inputDistance();
}

void Playback::startOver() {
    loop_.restart();
    resampler_.reset();
}

// Discards what the ring holds before position `k`.
void Playback::skipTo(std::uint64_t k) {
    if (const std::uint64_t next = ring_.readPosition(); next < k) {
        (void)ring_.discard(k - next);
        stats_.trimmedFrames.fetch_add(k - next, std::memory_order_relaxed);
    }
}

// Lowest headroom (ring fill beyond what a read takes) over one second, for
// the status line.
void Playback::trackHeadroom(std::int64_t headroom, ma_uint32 frameCount) {
    windowMinHeadroom_ = std::min(windowMinHeadroom_, headroom);
    windowFrames_ += frameCount;
    if (windowFrames_ >= config_.deviceRate) {
        stats_.headroom.store(windowMinHeadroom_, std::memory_order_relaxed);
        windowMinHeadroom_ = std::numeric_limits<std::int64_t>::max();
        windowFrames_ = 0;
    }
}

void Playback::publishLoop() {
    stats_.loopPhase.store(static_cast<int>(loop_.phase()), std::memory_order_relaxed);
    stats_.correction.store(loop_.correction(), std::memory_order_relaxed);
    stats_.delayError.store(loop_.error() / config_.stream.sampleRate, std::memory_order_relaxed);
    stats_.realigns.store(loop_.realigns(), std::memory_order_relaxed);
}

void Playback::playSilence(std::int16_t* output, ma_uint32 frameCount) const {
    std::memset(output, 0, frameCount * config_.stream.bytesPerFrame());
}

void Playback::log() {
    const PlayoutRecord record{heardLocal_, heardMaster_, loop_.error() / config_.stream.sampleRate, loop_.correction()};
    if (log_ != nullptr && !log_->push(record)) {
        stats_.logOverflows.fetch_add(1, std::memory_order_relaxed);
    }
}
