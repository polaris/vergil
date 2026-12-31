#ifndef SERVO_H
#define SERVO_H

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>

constexpr double kDefaultAcquireBandwidth = 0.5;
constexpr double kDefaultLockBandwidth = 0.05;

struct ClockMapping {
    double localRef;     // a local steady_clock instant, seconds
    double masterRef;    // the master time at that instant
    double skew;         // master seconds per local second, minus 1
    // New for every fresh estimate, after a reset and the seeding that follows
    // it. Within one generation the mapping moves in small steps only; across
    // a change it may jump.
    std::uint32_t generation = 0;
};

struct State {
    enum Value { Unsynced, Acquiring, Locked, Holdover } value = Unsynced;
    double holdoverAge = 0;  // seconds since the last sample; only in Holdover
};

// A mapping that no longer gets samples keeps running on its last skew. This
// long without one, at 8 samples/s, is no longer jitter but a silent master.
constexpr double kHoldoverAfter = 2.0;  // seconds

/// The servo itself never notices that samples have stopped, since it only runs
/// when one arrives. `sinceSample` adds that: seconds since the last one.
[[nodiscard]] State withHoldover(State::Value servo, double sinceSample) noexcept;

[[nodiscard]] const char* toString(State::Value value) noexcept;

class Servo {
public:
    void configure(double acquireBandwidthHz, double lockBandwidthHz);
    void reset();
    /// a = t2-t1 (master->slave leg), b = t4-t3 (slave->master leg). Their mean
    /// is the delay, and says how far to trust the sample. Each on its own only
    /// goes into floorA() and floorB().
    void addSample(double localSeconds, double masterSeconds,
                   std::chrono::nanoseconds a, std::chrono::nanoseconds b);

    /// Convenience for a caller that only has the round-trip mean: assume the
    /// two legs were equal. This cannot see path asymmetry, so real callers
    /// should pass both legs.
    void addSample(double localSeconds, double masterSeconds,
                   std::chrono::nanoseconds delay) {
        addSample(localSeconds, masterSeconds, delay, delay);
    }

    /// Per-leg floors, for diagnosing path asymmetry: their difference is twice
    /// the systematic offset the two-way exchange cannot detect. Picking samples
    /// does not remove it -- measured here, keeping only the best third of them
    /// moved the systematic by under 15% -- because the asymmetry is in the
    /// floors, not in the queueing tail.
    [[nodiscard]] std::chrono::nanoseconds floorA() const;
    [[nodiscard]] std::chrono::nanoseconds floorB() const;

    [[nodiscard]] std::optional<ClockMapping> mapping() const;
    [[nodiscard]] State state() const;
    [[nodiscard]] std::chrono::nanoseconds pathDelay() const;

    /// Samples that changed nothing, because their delay explains their error.
    [[nodiscard]] std::uint64_t explained() const;
    [[nodiscard]] std::uint64_t tooSoon() const;

private:
    State state_ = {};
    double acquireBw_ = kDefaultAcquireBandwidth;
    double lockBw_ = kDefaultLockBandwidth;
    double acquireStart_ = 0.0;
    double corrected_ = 0.0;     // local time of the last sample that moved the mapping
    std::optional<ClockMapping> current_;

    /// Rolling window over one quantity, for its floor: the value when nothing
    /// is held up.
    class Window {
    public:
        void add(std::chrono::nanoseconds v);
        void reset();
        [[nodiscard]] std::chrono::nanoseconds floor() const { return floor_; }
    private:
        static constexpr std::size_t kSize = 64;   // ~8 s at 8 samples/s
        std::array<std::chrono::nanoseconds, kSize> v_{};
        std::size_t count_ = 0, next_ = 0;
        std::chrono::nanoseconds floor_{0};
    };

    Window legA_;   // master -> slave
    Window legB_;   // slave  -> master
    Window delay_;  // half the round trip: free of the clocks' offset, unlike the legs

    // seeding
    struct Seed { double L, M; std::chrono::nanoseconds delay; };
    std::array<Seed, 8> seeds_;
    std::size_t seedCount_ = 0;

    // bookkeeping
    std::uint64_t accepted_ = 0, explained_ = 0, tooSoon_ = 0;
    int consecutiveLarge_ = 0;
    std::uint32_t generations_ = 0;     // not reset: it numbers the estimates
};

[[nodiscard]] double localToMaster(double local, const ClockMapping& mapping) noexcept;
[[nodiscard]] double masterToLocal(double master, const ClockMapping& mapping) noexcept;

#endif // SERVO_H