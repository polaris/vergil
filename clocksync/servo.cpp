#include "servo.h"
#include <algorithm>
#include <cmath>
#include <numbers>

void Servo::configure(double acquireBandwidthHz, double lockBandwidthHz) {
    acquireBw_ = acquireBandwidthHz;
    lockBw_    = lockBandwidthHz;
}

void Servo::reset() {
    current_.reset();
    state_ = State{};
    acquireStart_ = 0.0;
    corrected_ = 0.0;
    seedCount_ = 0;
    legA_.reset();
    legB_.reset();
    delay_.reset();
    accepted_ = 0;
    explained_ = 0;
    tooSoon_ = 0;
    consecutiveLarge_ = 0;
}

void Servo::Window::add(std::chrono::nanoseconds v) {
    v_[next_] = v;
    next_ = (next_ + 1) % kSize;
    if (count_ < kSize) ++count_;
    floor_ = *std::min_element(v_.begin(), v_.begin() + static_cast<std::ptrdiff_t>(count_));
}

void Servo::Window::reset() {
    v_.fill(std::chrono::nanoseconds{0});
    count_ = 0;
    next_  = 0;
    floor_ = std::chrono::nanoseconds{0};
}

void Servo::addSample(double localSeconds, double masterSeconds,
                      std::chrono::nanoseconds a, std::chrono::nanoseconds b) {
    // 1. windows first: how far to trust a sample depends on them. Every sample
    //    goes in, also one that will change nothing. Otherwise a way that has
    //    become longer for good would be doubted forever.
    const auto delay = (a + b) / 2;
    legA_.add(a);
    legB_.add(b);
    delay_.add(delay);

    // 2. seeding
    if (!current_) {
        seeds_[seedCount_++] = {localSeconds, masterSeconds, delay};
        if (seedCount_ < seeds_.size()) return;
        const auto& best = *std::min_element(seeds_.begin(), seeds_.end(),
            [](const Seed& x, const Seed& y) { return x.delay < y.delay; });
        current_ = ClockMapping{.localRef = best.L, .masterRef = best.M, .skew = 0.0, .generation = ++generations_};
        acquireStart_ = localSeconds;
        corrected_    = best.L;
        state_.value  = State::Acquiring;
        return;
    }

    if (localSeconds - current_->localRef < 0.01) {
        ++tooSoon_;
        return;
    }

    // 3. what the delay does not explain
    // Time lost on the way, beyond what the quickest exchange of the window
    // took, shifts a sample by up to half of it. So an error within that says
    // nothing about the clocks, and only the rest of it counts. A limit on the
    // legs could not do this: they also grow when a clock changes its rate, and
    // it would keep good samples out just when they are needed.
    const double predicted = localToMaster(localSeconds, *current_);
    const double error = masterSeconds - predicted;
    const double doubt = std::chrono::duration<double>(delay - delay_.floor()).count();
    const double e = std::copysign(std::max(std::abs(error) - doubt, 0.0), error);

    if (std::abs(e) > 1e-3) {
        if (++consecutiveLarge_ >= 5) { reset(); return; }
    } else {
        consecutiveLarge_ = 0;
    }

    // 4. correcting
    // The time since the mapping was last corrected: samples that said nothing
    // do not use it up.
    const double T = localSeconds - corrected_;
    const double elapsed = localSeconds - acquireStart_;
    const double bw = lockBw_ + (acquireBw_ - lockBw_) * std::exp(-elapsed / 2.0);
    const double w_n = 2.0 * std::numbers::pi * bw;
    double w = w_n * T;
    if (w > 0.4) w = 0.4;
    const double gainP = std::numbers::sqrt2 * w;   // proportional
    const double gainI = w * w / T;                 // integral, per second

    current_->localRef  = localSeconds;
    current_->masterRef = predicted + gainP * e;
    current_->skew     += gainI * e;
    if (e != 0.0) {
        corrected_ = localSeconds;
    } else {
        ++explained_;
    }

    ++accepted_;
    if (state_.value == State::Acquiring &&
        localSeconds - acquireStart_ > 8.0 && accepted_ >= 32) {
        state_.value = State::Locked;
    }
}

std::optional<ClockMapping> Servo::mapping() const {
    return current_;
}

State Servo::state() const {
    return state_;
}


std::chrono::nanoseconds Servo::pathDelay() const { return delay_.floor(); }
std::chrono::nanoseconds Servo::floorA() const { return legA_.floor(); }
std::chrono::nanoseconds Servo::floorB() const { return legB_.floor(); }
std::uint64_t Servo::explained() const { return explained_; }
std::uint64_t Servo::tooSoon() const { return tooSoon_; }

[[nodiscard]] double localToMaster(double local, const ClockMapping& mapping) noexcept {
    return mapping.masterRef + (local - mapping.localRef) * (1.0 + mapping.skew);
}

[[nodiscard]] double masterToLocal(double master, const ClockMapping& mapping) noexcept {
    return mapping.localRef + (master - mapping.masterRef) / (1.0 + mapping.skew);
}

State withHoldover(State::Value servo, double sinceSample) noexcept {
    if (servo == State::Unsynced || sinceSample <= kHoldoverAfter) {
        return {.value = servo};
    }
    return {.value = State::Holdover, .holdoverAge = sinceSample};
}

const char* toString(State::Value value) noexcept {
    switch (value) {
        case State::Unsynced:  return "unsynced";
        case State::Acquiring: return "acquiring";
        case State::Locked:    return "locked";
        case State::Holdover:  return "holdover";
    }
    return "unknown";
}
