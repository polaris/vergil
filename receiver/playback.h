#ifndef PLAYBACK_H
#define PLAYBACK_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

#include <miniaudio.h>

#include "audio_packet.h"
#include "gain.h"
#include "playout_log.h"
#include "rate_loop.h"
#include "receive_stats.h"
#include "resampler.h"
#include "servo.h"
#include "stream_ring.h"
#include "time_filter.h"

// The audio thread's side of the receiver. Every callback measures how far
// off its sound will be heard, steers the resampling ratio from that (see
// rate_loop.h), and reads exactly what the resampler needs from the ring.
//
// Nothing here locks or allocates once configure() has run. Like the
// StreamAssembler it has no clock of its own, so tests can drive it.
class Playback {
public:
    using Clock = std::chrono::steady_clock;

    struct Config {
        streaming::StreamFormat stream;
        unsigned int deviceRate = 0;
        std::size_t framesPerCallback = 0;  // expected; the callback may differ
        double outputLatency = 0.0;         // seconds, callback start to speaker
        Clock::time_point origin;
    };

    // `log` may be null: then nothing is logged.
    Playback(StreamRing& ring, ReportQueue& reports, PlaybackStats& stats, Gain& gain, PlayoutQueue* log);

    Playback(const Playback&) = delete;
    Playback& operator=(const Playback&) = delete;

    // Allocates: before the device starts.
    void configure(const Config& config);

    // One callback of the device, which began at `now`. `mapping` is the clock
    // sync's current one, if any.
    void play(std::int16_t* output, ma_uint32 frameCount, Clock::time_point now,
              const std::optional<ClockMapping>& mapping);

private:
    [[nodiscard]] double trackDeviceClock(ma_uint32 frameCount, Clock::time_point now);
    [[nodiscard]] std::optional<double> timingError(double tD, const std::optional<ClockMapping>& mapping);
    void startOver();
    void skipTo(std::uint64_t k);
    void trackHeadroom(std::int64_t headroom, ma_uint32 frameCount);
    void publishLoop();
    void playSilence(std::int16_t* output, ma_uint32 frameCount) const;
    void log();

    StreamRing& ring_;
    ReportQueue& reports_;
    PlaybackStats& stats_;
    Gain& gain_;
    PlayoutQueue* const log_;

    Config config_;
    double originSeconds_ = 0.0;            // origin as clocksync's local time: seconds since the steady epoch

    TimeFilter timeFilter_;
    PresentationTimeline timeline_;
    std::optional<ClockMapping> mapping_;   // the last one read
    double heardLocal_ = 0.0;               // when this callback is heard, local and master time
    double heardMaster_ = 0.0;
    RateLoop loop_;
    Resampler resampler_;
    std::int64_t windowMinHeadroom_ = std::numeric_limits<std::int64_t>::max();
    std::size_t windowFrames_ = 0;
};

#endif  // PLAYBACK_H
