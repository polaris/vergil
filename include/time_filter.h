#ifndef TIME_FILTER_H
#define TIME_FILTER_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

#include <miniaudio.h>

class TimeFilter {
public:
    // A callback further off than this (or two periods, if that is more) says
    // something about a busy host, not about the device's clock.
    static constexpr double kOutlierSeconds = 0.020;
    // The callbacks a stall held up all run at once when it ends, so they close
    // in. When they keep their distance for so long instead, it was no hiccup:
    // the device lost or skipped audio, and its frames now lie elsewhere.
    static constexpr double kSteadySeconds = 0.05;
    // The same when they have been that far off for so long, whatever they do.
    static constexpr double kLostSeconds = 0.25;
    // No audio clock is further off its nominal rate, relative to it. The
    // receivers could not follow one either (RateLoop::Config::maxCorrection).
    static constexpr double kMaxDeviation = 0.005;

    // For the first `startSeconds` after a reset the filter runs at
    // `startBandwidth`, so a start-up disturbance (a burst of callbacks as a
    // device starts) settles in about a second rather than half a minute at
    // `bandwidth`. A changed bandwidth keeps the filter's state.
    // `steadySeconds` is for times that do not come from a device.
    void configure(double bandwidth, ma_uint32 framesPerPeriod, double nominalRate,
                   double startBandwidth = 0.0, double startSeconds = 0.0,
                   double steadySeconds = kSteadySeconds) {
        framesPerPeriod_ = framesPerPeriod;
        nominalPeriod_ = static_cast<double>(framesPerPeriod) / nominalRate;
        bandwidth_ = bandwidth;
        startBandwidth_ = startBandwidth > 0.0 ? startBandwidth : bandwidth;
        startFrames_ = static_cast<std::uint64_t>(startSeconds * nominalRate);
        outlier_ = std::max(kOutlierSeconds, 2.0 * nominalPeriod_);
        steadySeconds_ = steadySeconds;
        setGains(starting_ ? startBandwidth_ : bandwidth_);
    }

    void reset(double t) noexcept {
        starting_ = startFrames_ > 0;
        setGains(starting_ ? startBandwidth_ : bandwidth_);
        t0_ = t;
        e2_ = nominalPeriod_;
        t1_ = t + e2_;
        n0_ = 0;
        n1_ = framesPerPeriod_;
        error_ = 0.0;
        outlying_ = lost_ = false;
        ready_ = true;
    }

    void update(double t) noexcept {
        error_ = t - t1_;
        t0_ = t1_;
        if (std::abs(error_) > outlier_) {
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
            t1_ += b_ * error_ + e2_;
            e2_ = std::clamp(e2_ + c_ * error_, nominalPeriod_ * (1.0 - kMaxDeviation), nominalPeriod_ * (1.0 + kMaxDeviation));
            outlying_ = lost_ = false;
        }

        n0_ = n1_;
        n1_ += framesPerPeriod_;

        if (starting_ && n0_ >= startFrames_) {
            starting_ = false;
            setGains(bandwidth_);
        }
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
    void setGains(double bandwidth) noexcept {
        const double w = 2.0 * std::numbers::pi * bandwidth * nominalPeriod_;
        b_ = std::numbers::sqrt2 * w;
        c_ = w * w;
    }

    double b_ = 0.0, c_ = 0.0;
    double bandwidth_ = 0.0, startBandwidth_ = 0.0;
    std::uint64_t startFrames_ = 0;
    bool starting_ = false;
    double nominalPeriod_ = 0.0;
    double outlier_ = 0.0, steadySeconds_ = 0.0;
    double outlyingSince_ = 0.0, steadySince_ = 0.0;
    double distance_ = 0.0;     // the error at steadySince_, and about the same since
    bool outlying_ = false, lost_ = false;
    ma_uint32 framesPerPeriod_ = 0;

    double t0_ = 0.0, t1_ = 0.0, e2_ = 0.0, error_ = 0.0;
    std::uint64_t n0_ = 0, n1_ = 0;
    bool ready_ = false;
};

#endif  // TIME_FILTER_H