#include "servo.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>

using Catch::Approx;
using namespace std::chrono_literals;

namespace {

constexpr double kInterval = 0.125;   // 8 samples/s, the production rate
constexpr double kOffset   = 1234.5;  // master - local at local == 0
constexpr double kSkew     = 20e-6;   // 20 ppm

constexpr double masterAt(double local) noexcept {
    return kOffset + local * (1.0 + kSkew);
}

/// A configured servo whose mapping has just been engaged by the 8 seed
/// samples, all with the same delay. Returns the local time of the next slot.
double seed(Servo& servo, std::chrono::nanoseconds delay = 1ms) {
    servo.configure(0.5, 0.05);
    double local = 0.0;
    for (int i = 0; i < 8; ++i) {
        servo.addSample(local, masterAt(local), delay);
        local += kInterval;
    }
    return local;
}

}  // namespace

TEST_CASE("localToMaster and masterToLocal are inverses", "[servo]") {
    const ClockMapping mapping{.localRef = 10.0, .masterRef = 1000.0, .skew = 37e-6};

    REQUIRE(localToMaster(mapping.localRef, mapping) == Approx(mapping.masterRef));
    REQUIRE(masterToLocal(mapping.masterRef, mapping) == Approx(mapping.localRef));

    for (double local : {0.0, 10.0, 12.5, 1e4}) {
        const double master = localToMaster(local, mapping);
        REQUIRE(masterToLocal(master, mapping) == Approx(local).margin(1e-9));
    }
}

TEST_CASE("a fresh servo is unsynced", "[servo]") {
    Servo servo;
    servo.configure(0.5, 0.05);

    REQUIRE(servo.state().value == State::Unsynced);
    REQUIRE_FALSE(servo.mapping().has_value());
    REQUIRE(servo.explained() == 0);
    REQUIRE(servo.tooSoon() == 0);
}

TEST_CASE("the servo seeds from eight samples and picks the lowest delay", "[servo]") {
    Servo servo;
    servo.configure(0.5, 0.05);

    // Delays fall steadily, so the last seed is the one that should win.
    double local = 0.0;
    for (int i = 0; i < 7; ++i) {
        servo.addSample(local, masterAt(local), std::chrono::milliseconds{10 - i});
        REQUIRE_FALSE(servo.mapping().has_value());
        REQUIRE(servo.state().value == State::Unsynced);
        local += kInterval;
    }

    servo.addSample(local, masterAt(local), 3ms);

    REQUIRE(servo.mapping().has_value());
    REQUIRE(servo.state().value == State::Acquiring);
    REQUIRE(servo.mapping()->localRef == Approx(local));
    REQUIRE(servo.mapping()->masterRef == Approx(masterAt(local)));
    REQUIRE(servo.mapping()->skew == Approx(0.0));
}

TEST_CASE("the servo locks and converges on the injected skew", "[servo]") {
    Servo servo;
    double local = seed(servo);

    REQUIRE(servo.state().value == State::Acquiring);

    // Lock needs both >8 s since acquisition started and >=32 accepted samples.
    constexpr int kSamples = 800;  // 100 s at 8/s
    for (int i = 0; i < kSamples; ++i) {
        servo.addSample(local, masterAt(local), 1ms);
        local += kInterval;
    }

    REQUIRE(servo.state().value == State::Locked);
    REQUIRE(servo.tooSoon() == 0);

    const auto mapping = servo.mapping();
    REQUIRE(mapping.has_value());
    REQUIRE(mapping->skew == Approx(kSkew).margin(2e-6));

    // The property that actually matters: the mapping predicts master time.
    for (double ahead : {0.0, 1.0, 10.0}) {
        const double t = local + ahead;
        REQUIRE(localToMaster(t, *mapping) == Approx(masterAt(t)).margin(1e-5));
    }
}

TEST_CASE("the path delay is the quickest of the last 64 samples", "[servo]") {
    Servo servo;
    double local = seed(servo, 3ms);
    const auto add = [&](std::chrono::nanoseconds delay) {
        servo.addSample(local, masterAt(local), delay);
        local += kInterval;
    };
    REQUIRE(servo.pathDelay() == std::chrono::nanoseconds{3ms});

    add(1ms);
    for (int i = 0; i < 63; ++i) {
        add(4ms);
        REQUIRE(servo.pathDelay() == std::chrono::nanoseconds{1ms});
    }

    // The way has become longer for good. Samples that changed nothing went
    // into the window too, or the quick one would never leave it.
    add(4ms);
    REQUIRE(servo.pathDelay() == std::chrono::nanoseconds{4ms});
}

TEST_CASE("samples arriving too soon are counted and ignored", "[servo]") {
    Servo servo;
    const double local = seed(servo);

    const auto before = servo.mapping();
    REQUIRE(before.has_value());

    // Less than 10 ms since the reference: the interval is too short for a
    // meaningful frequency estimate.
    servo.addSample(before->localRef + 0.005, masterAt(local), 1ms);

    REQUIRE(servo.tooSoon() == 1);
    REQUIRE(servo.mapping()->localRef == Approx(before->localRef));
}

TEST_CASE("five consecutive large errors reset the servo", "[servo]") {
    Servo servo;
    double local = seed(servo);

    // A full second off — far beyond the 1 ms tolerance, and far more than the
    // loop can pull in per sample, so every one of these counts as large.
    for (int i = 0; i < 4; ++i) {
        servo.addSample(local, masterAt(local) + 1.0, 1ms);
        REQUIRE(servo.mapping().has_value());
        local += kInterval;
    }

    servo.addSample(local, masterAt(local) + 1.0, 1ms);

    REQUIRE_FALSE(servo.mapping().has_value());
    REQUIRE(servo.state().value == State::Unsynced);
}

TEST_CASE("reset clears the mapping, the delay window and the counters", "[servo]") {
    Servo servo;
    double local = seed(servo);

    for (int i = 0; i < 20; ++i) {
        servo.addSample(local, masterAt(local), 1ms);
        local += kInterval;
    }
    const auto explained = servo.explained();
    servo.addSample(local, masterAt(local), 50ms);   // too late to say anything
    local += kInterval;
    servo.addSample(local, masterAt(local), 1ms);
    servo.addSample(local + 0.001, masterAt(local), 1ms);  // too soon

    REQUIRE(servo.explained() > explained);
    REQUIRE(servo.tooSoon() == 1);

    servo.reset();

    REQUIRE_FALSE(servo.mapping().has_value());
    REQUIRE(servo.state().value == State::Unsynced);
    REQUIRE(servo.explained() == 0);
    REQUIRE(servo.tooSoon() == 0);
    REQUIRE(servo.pathDelay() == std::chrono::nanoseconds{0});
}

TEST_CASE("each fresh estimate gets a new generation", "[servo]") {
    Servo servo;
    double local = seed(servo);
    const std::uint32_t first = servo.mapping()->generation;
    REQUIRE(first != 0);

    // Updates within an estimate keep it.
    for (int i = 0; i < 20; ++i) {
        servo.addSample(local, masterAt(local), 1ms);
        local += kInterval;
    }
    REQUIRE(servo.mapping()->generation == first);

    // A reset and the seeding after it start the next one.
    servo.reset();
    for (int i = 0; i < 8; ++i) {
        servo.addSample(local, masterAt(local), 1ms);
        local += kInterval;
    }
    REQUIRE(servo.mapping()->generation == first + 1);
}

TEST_CASE("holdover begins once samples stop, and only with an estimate", "[servo]") {
    REQUIRE(withHoldover(State::Locked, 0.1).value == State::Locked);
    REQUIRE(withHoldover(State::Acquiring, kHoldoverAfter).value == State::Acquiring);

    const State held = withHoldover(State::Locked, 5.0);
    REQUIRE(held.value == State::Holdover);
    REQUIRE(held.holdoverAge == 5.0);

    // Nothing to hold over: no estimate, whatever the age.
    REQUIRE(withHoldover(State::Unsynced, 100.0).value == State::Unsynced);
}
