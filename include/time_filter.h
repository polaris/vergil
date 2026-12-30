#ifndef TIME_FILTER_H
#define TIME_FILTER_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

#include <miniaudio.h>

class TimeFilter {
public:
    // A callback later than this (or two periods, if that is more) says
    // something about a busy host, not about the device's clock. One as much too
    // early says that the line is late: no host makes a callback early.
    static constexpr double kOutlierSeconds = 0.020;
    // The callbacks a stall held up all run at once when it ends, so they close
    // in. When they keep their distance for so long instead, it was no hiccup:
    // the device lost audio, and its frames now lie elsewhere.
    static constexpr double kSteadySeconds = 0.05;
    // The same when they have been that far off for so long, whatever they do.
    static constexpr double kLostSeconds = 0.25;
    // A busy host makes a callback late, never early, so what a late one says is
    // mostly about the host. It counts up to this much, on top of what all
    // callbacks were late in the last kSharedSeconds, up to twice that. What they
    // have in common is no accident of the host: the device lost a little audio.
    static constexpr double kLateSeconds = 0.0005;
    static constexpr double kSharedSeconds = 0.5;
    // Callbacks no further apart than this part of a period run at the same
    // moment, and are late or early together, by the mean of them. A device that
    // asks for several callbacks' worth of audio at a time gets them that way.
    static constexpr double kSameMoment = 0.25;
    // No audio clock is further off its nominal rate, relative to it. The
    // receivers could not follow one either (RateLoop::Config::maxCorrection).
    static constexpr double kMaxDeviation = 0.005;

    // After a reset the filter runs at `startBandwidth`, so a start-up
    // disturbance (a burst of callbacks as a device starts) settles in about a
    // second rather than half a minute at `bandwidth`. From there it falls to
    // `bandwidth`, with the time constant `startSeconds`. A switch would keep
    // for long whatever rate the fast filter happened to have at that moment.
    // A changed bandwidth keeps the filter's state.
    // `steadySeconds` is for times that do not come from a device.
    void configure(double bandwidth, ma_uint32 framesPerPeriod, double nominalRate,
                   double startBandwidth = 0.0, double startSeconds = 0.0,
                   double steadySeconds = kSteadySeconds) {
        framesPerPeriod_ = framesPerPeriod;
        nominalPeriod_ = static_cast<double>(framesPerPeriod) / nominalRate;
        bandwidth_ = bandwidth;
        startBandwidth_ = startBandwidth > 0.0 ? startBandwidth : bandwidth;
        startFrames_ = startSeconds * nominalRate;
        outlier_ = std::max(kOutlierSeconds, 2.0 * nominalPeriod_);
        steadySeconds_ = steadySeconds;
        setGains();
    }

    void reset(double t) noexcept {
        t0_ = t;
        e2_ = nominalPeriod_;
        t1_ = t + e2_;
        n0_ = 0;
        n1_ = framesPerPeriod_;
        setGains();
        error_ = 0.0;
        // The first callback is on the line, by definition.
        lastMoment_ = windowStart_ = t;
        sum_ = least_ = leastBefore_ = 0.0;
        count_ = 1;
        outlying_ = lost_ = false;
        ready_ = true;
    }

    void update(double t) noexcept {
        error_ = t - t1_;
        t0_ = t1_;
        if (error_ > outlier_) {
            // Followed, a single late callback would bend phase and rate for
            // many seconds. The prediction is the better guess.
            t1_ += e2_;
            // By the time that passed, not by the callbacks: a stall ends with
            // many of them at the same moment.
            if (!outlying_) {
                outlyingSince_ = t;
            }
            if (!outlying_ || std::abs(error_ - distance_) > outlier_ / 2.0) {
                steadySince_ = t;
                distance_ = error_;
            }
            outlying_ = true;
            lost_ = t - steadySince_ >= steadySeconds_ || t - outlyingSince_ >= kLostSeconds;
        } else {
            const double counted = count(t);
            t1_ += b_ * counted + e2_;
            e2_ = std::clamp(e2_ + c_ * counted, nominalPeriod_ * (1.0 - kMaxDeviation), nominalPeriod_ * (1.0 + kMaxDeviation));
            outlying_ = false;
            // It began with a late callback, or the device skipped audio.
            lost_ = sum_ / count_ < -outlier_;
        }

        n0_ = n1_;
        n1_ += framesPerPeriod_;
        setGains();
    }

    void skip(std::uint32_t missing) noexcept {
        t1_ += missing * e2_;
        n0_ += missing * framesPerPeriod_;
        n1_ += missing * framesPerPeriod_;
    }

    // The callbacks no longer fit the filter's line, and will not return to it:
    // reset() it. Not done here, because the timeline jumps with it.
    [[nodiscard]] bool lost() const { return lost_; }

    [[nodiscard]] bool ready() const { return ready_; }
    [[nodiscard]] double time() const { return t0_; }
    [[nodiscard]] double nextTime() const { return t1_; }   // predicted time of the next period
    [[nodiscard]] std::uint64_t frame() const { return n0_; }
    [[nodiscard]] double period() const { return e2_; }
    [[nodiscard]] double error() const { return error_; }
    [[nodiscard]] double rate() const { return framesPerPeriod_ / e2_; }
    [[nodiscard]] ma_uint32 framesPerPeriod() const { return framesPerPeriod_; }
    void invalidate() { ready_ = false; }

private:
    // The part of error_ that counts. All of it, unless callbacks are late.
    double count(double t) noexcept {
        if (t - lastMoment_ > kSameMoment * nominalPeriod_) {
            const double mean = sum_ / count_;
            if (lastMoment_ - windowStart_ >= kSharedSeconds) {
                leastBefore_ = least_;
                least_ = mean;
                windowStart_ = lastMoment_;
            }
            least_ = std::min(least_, mean);
            sum_ = 0.0;
            count_ = 0;
        }
        lastMoment_ = t;

        const double limit = kLateSeconds + std::max(std::min(least_, leastBefore_), 0.0);
        const double before = std::min(sum_, count_ * limit);
        sum_ += error_;
        ++count_;
        return std::min(sum_, count_ * limit) - before;
    }

    // For the bandwidth at the present time after the reset.
    void setGains() noexcept {
        const double start = startFrames_ > 0.0 ? std::exp(-static_cast<double>(n0_) / startFrames_) : 0.0;
        const double bandwidth = bandwidth_ + (startBandwidth_ - bandwidth_) * start;
        const double w = 2.0 * std::numbers::pi * bandwidth * nominalPeriod_;
        b_ = std::numbers::sqrt2 * w;
        c_ = w * w;
    }

    double b_ = 0.0, c_ = 0.0;
    double bandwidth_ = 0.0, startBandwidth_ = 0.0;
    double startFrames_ = 0.0;
    double nominalPeriod_ = 0.0;
    double outlier_ = 0.0, steadySeconds_ = 0.0;
    double outlyingSince_ = 0.0, steadySince_ = 0.0;
    double distance_ = 0.0;     // the error at steadySince_, and about the same since
    double lastMoment_ = 0.0;   // when callbacks last ran, outliers aside
    double sum_ = 0.0;          // of the errors at that moment
    unsigned count_ = 0;        // of them
    double windowStart_ = 0.0;
    double least_ = 0.0, leastBefore_ = 0.0;    // mean error of the least late moment, in this window and the one before
    bool outlying_ = false, lost_ = false;
    ma_uint32 framesPerPeriod_ = 0;

    double t0_ = 0.0, t1_ = 0.0, e2_ = 0.0, error_ = 0.0;
    std::uint64_t n0_ = 0, n1_ = 0;
    bool ready_ = false;
};

#endif  // TIME_FILTER_H