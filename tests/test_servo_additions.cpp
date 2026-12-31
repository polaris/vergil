// Coverage for what the two legs of an exchange say: how far off a delay can put
// a sample, and what is left when the clocks themselves change.
//
// Every case in test_servo.cpp passes a single `delay`, so it goes through the
// symmetric overload and a == b. Real legs differ: they contain the offset
// between the clocks, and rarely take equally long. These cases make them the
// way ClockSync does.

#include "servo.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <random>

using namespace std::chrono_literals;

namespace {

constexpr double kInterval = 0.125;   // 8 samples/s, the production rate
constexpr double kOffset   = 1234.5;  // master - local at local == 0
constexpr double kSkew     = 20e-6;   // 20 ppm

constexpr double masterAt(double local) noexcept {
    return kOffset + local * (1.0 + kSkew);
}

/// What a clock shows, for any moment of the time that passes for everyone.
using Reading = std::function<double(double)>;

/// One exchange, as ClockSync makes a sample of it: the master sends at `now`,
/// the message is `there` seconds under way and the answer `back` seconds. What
/// one way takes longer than the other shifts the sample by half the
/// difference, and the legs contain the offset between the clocks.
void exchange(Servo& servo, const Reading& master, const Reading& local, double now, double there, double back) {
    const auto ns = [](double seconds) {
        return std::chrono::nanoseconds{std::llround(seconds * 1e9)};
    };
    const double arrived = now + there;
    const double answered = arrived + 2e-3;
    const double t1 = master(now), t2 = local(arrived), t3 = local(answered), t4 = master(answered + back);
    servo.addSample((t2 + t3) / 2, (t1 + t4) / 2, ns(t2 - t1), ns(t4 - t3));
}

/// How far the servo's master time is off at `now`.
double errorAt(const Servo& servo, const Reading& master, const Reading& local, double now) {
    return localToMaster(local(now), servo.mapping().value()) - master(now);
}

/// The usual pair: the master's clock shows the time, the local one runs at a
/// slightly different rate.
double masterClock(double now) { return now; }
Reading localClock(double skew = kSkew) {
    return [skew](double now) { return (now - kOffset) / (1.0 + skew); };
}
void exchange(Servo& servo, double now, double there, double back, double skew = kSkew) {
    exchange(servo, masterClock, localClock(skew), now, there, back);
}
double errorAt(const Servo& servo, double now, double skew = kSkew) {
    return errorAt(servo, masterClock, localClock(skew), now);
}

}  // namespace

TEST_CASE("an exchange with one slow way changes nothing", "[servo]") {
    // The harmful kind: 8 ms lost on one way put the sample 4 ms off. The delay
    // shows the same 4 ms, so there is nothing left to correct.
    for (const bool wayThere : {true, false}) {
        CAPTURE(wayThere);
        Servo servo;
        servo.configure(0.5, 0.05);
        double now = 5000.0;
        for (int i = 0; i < 40; ++i, now += kInterval) exchange(servo, now, 1e-3, 1e-3);
        const auto before = servo.mapping().value();

        exchange(servo, now, wayThere ? 9e-3 : 1e-3, wayThere ? 1e-3 : 9e-3);
        const auto after = servo.mapping().value();
        CHECK(after.localRef > before.localRef);
        CHECK(std::abs(after.masterRef - localToMaster(after.localRef, before)) < 1e-6);
        CHECK(std::abs(after.skew - before.skew) < 1e-7);
    }
}

TEST_CASE("per-leg floors expose path asymmetry", "[servo]") {
    Servo servo;
    servo.configure(0.5, 0.05);

    double local = 0.0;

    // A constant 400 us asymmetry on every exchange. This is the shape no choice
    // of samples can remove -- it lives in the floors, not in the queueing
    // tail -- so floorA/floorB is the only way it becomes visible.
    for (int i = 0; i < 40; ++i) {
        servo.addSample(local, masterAt(local), 1000us, 1400us);
        local += kInterval;
    }

    CHECK(servo.floorA() == 1000us);
    CHECK(servo.floorB() == 1400us);

    // The systematic offset a two-way exchange is structurally unable to
    // detect is half the difference between the legs.
    CHECK((servo.floorB() - servo.floorA()) / 2 == 200us);

    // pathDelay() still reports the combined figure, for sizing a buffer.
    CHECK(servo.pathDelay() == 1200us);
}

TEST_CASE("a message held up in the first seconds does not move the clock", "[servo]") {
    // On a busy host a message may lie around for tens of milliseconds. In the
    // first seconds the servo follows fast, so such a sample used to move the
    // mapping by a third of its delay, and bend its rate by more than any clock
    // is off.
    for (const double heldUp : {0.04, 0.2}) {
        for (const bool wayThere : {true, false}) {
            for (int late = 8; late < 40; ++late) {
                CAPTURE(heldUp, wayThere, late);
                Servo servo;
                servo.configure(0.5, 0.05);
                for (int i = 0; i < 80; ++i) {
                    const double extra = i == late ? heldUp : 0.0;
                    const double now = 5000.0 + i * kInterval;
                    exchange(servo, now, 1e-4 + (wayThere ? extra : 0.0), 1e-4 + (wayThere ? 0.0 : extra));
                    if (servo.mapping()) {
                        REQUIRE(std::abs(errorAt(servo, now + 0.1)) < 5e-5);
                        REQUIRE(std::abs(servo.mapping()->skew) < 1e-4);
                    }
                }
            }
        }
    }
}

TEST_CASE("only the part of an error that the delay cannot explain counts", "[servo]") {
    // The same error, once with a delay that explains it, once without.
    const auto movedBy = [](std::chrono::nanoseconds extra) {
        Servo servo;
        servo.configure(0.5, 0.05);
        double local = 0.0;
        for (int i = 0; i < 12; ++i) {
            servo.addSample(local, kOffset + local, 1ms);
            local += kInterval;
        }
        servo.addSample(local, kOffset + local + 5e-4, 1ms + extra);
        return localToMaster(local, servo.mapping().value()) - (kOffset + local);
    };
    const double whole = movedBy(0us);
    CHECK(whole > 1e-4);
    CHECK(movedBy(500us) == Catch::Approx(0.0).margin(1e-9));
    CHECK(movedBy(250us) == Catch::Approx(whole / 2).epsilon(1e-6));
}

TEST_CASE("a sample that its delay explains changes nothing", "[servo]") {
    // The next one that says something then counts for all the time since the
    // last, as if the others had never come.
    const auto movedBy = [](int explained) {
        Servo servo;
        servo.configure(0.5, 0.05);
        double local = 0.0;
        for (int i = 0; i < 8; ++i) {
            servo.addSample(local, kOffset + local, 1ms);
            local += kInterval;
        }
        for (int i = 0; i < explained; ++i) {
            servo.addSample(local + i * kInterval, kOffset + local + i * kInterval + 1e-4, 3ms);
            REQUIRE(servo.mapping()->skew == 0.0);
        }
        local += 6 * kInterval;
        servo.addSample(local, kOffset + local + 1e-4, 1ms);
        REQUIRE(servo.explained() == static_cast<std::uint64_t>(explained));
        return localToMaster(local, servo.mapping().value()) - (kOffset + local);
    };
    CHECK(movedBy(0) > 5e-5);
    CHECK(movedBy(6) == Catch::Approx(movedBy(0)).epsilon(1e-6));
}

TEST_CASE("the servo follows a clock through a network that delays at random", "[servo]") {
    // A wireless network: 0.8 ms each way and 0.7 ms more on average, now and
    // then up to 20 ms. The clocks are 50 ppm apart, and after a minute one of
    // them runs 30 ppm faster, as when NTP starts to correct it.
    std::mt19937 rng{1};
    std::exponential_distribution<double> tail{1.0 / 7e-4};
    std::uniform_real_distribution<double> chance{0.0, 1.0};
    const auto delay = [&] {
        return 8e-4 + tail(rng) + (chance(rng) < 0.05 ? 0.02 * chance(rng) : 0.0);
    };
    constexpr double kChange = 60.0;
    const auto toLocal = [](double master) {
        return master * (1.0 + 5e-5) + std::max(0.0, master - kChange) * 3e-5;
    };
    const auto ns = [](double seconds) {
        return std::chrono::nanoseconds{std::llround(seconds * 1e9)};
    };

    Servo servo;
    servo.configure(0.5, 0.05);
    double sum = 0.0;
    int count = 0;
    for (double t1 = 0.0; t1 < 150.0; t1 += kInterval) {
        const double arrived = t1 + delay();
        const double answered = std::max(arrived, t1 + 0.02 * chance(rng));
        const double t2 = toLocal(arrived), t3 = toLocal(answered), t4 = answered + delay();
        servo.addSample((t2 + t3) / 2, (t1 + t4) / 2, ns(t2 - t1), ns(t4 - t3));
        if (servo.mapping()) {
            const double error = localToMaster(toLocal(t4), *servo.mapping()) - t4;
            REQUIRE(std::abs(error) < 1e-3);
            if ((t1 > 15.0 && t1 < kChange) || t1 > kChange + 30.0) {
                sum += error * error;
                ++count;
            }
        }
    }
    REQUIRE(servo.state().value == State::Locked);
    REQUIRE(servo.mapping()->generation == 1);
    REQUIRE(std::sqrt(sum / count) < 5e-5);     // settled: 50 us
}

TEST_CASE("the servo follows a clock that changes its rate", "[servo]") {
    // NTP corrects a clock by letting it run faster or slower for a while. One
    // leg then grows from sample to sample and the other shrinks, as if one way
    // had become longer. The samples are good, and never needed more.
    for (const double change : {1e-4, -1e-4, 4e-4, -4e-4}) {
        CAPTURE(change);
        const Reading local = [change](double now) {
            return now * (1.0 + kSkew) + std::max(0.0, now - 60.0) * change;
        };
        std::mt19937 rng{1};
        std::exponential_distribution<double> jitter{1.0 / 2e-5};
        Servo servo;
        servo.configure(0.5, 0.05);
        double worst = 0.0;
        for (double now = 0.0; now < 100.0; now += kInterval) {
            exchange(servo, masterClock, local, now, 1e-4 + jitter(rng), 1e-4 + jitter(rng));
            if (now > 10.0) {
                worst = std::max(worst, std::abs(errorAt(servo, masterClock, local, now + 0.1)));
            }
        }
        // A loop of 0.05 Hz is about 1.5 s of the change behind at most.
        CHECK(worst < 2.0 * std::abs(change));
        REQUIRE(servo.mapping().has_value());
        CHECK(servo.mapping()->generation == 1);
    }
}

TEST_CASE("another master's clock is noticed after five samples", "[servo]") {
    // Another host has taken over. The legs jump apart, by a little or by days.
    for (const double jump : {0.005, -0.005, 3600.0, -3600.0}) {
        CAPTURE(jump);
        const Reading master = [jump](double now) { return now < 30.0 ? now : now + jump; };
        Servo servo;
        servo.configure(0.5, 0.05);
        double now = 0.0;
        for (; now < 30.0; now += kInterval) exchange(servo, master, localClock(), now, 1e-4, 1e-4);
        REQUIRE(servo.state().value == State::Locked);

        for (int i = 0; i < 5; ++i, now += kInterval) exchange(servo, master, localClock(), now, 1e-4, 1e-4);
        CHECK(servo.state().value == State::Unsynced);
        for (int i = 0; i < 8; ++i, now += kInterval) exchange(servo, master, localClock(), now, 1e-4, 1e-4);
        REQUIRE(servo.mapping().has_value());
        CHECK(std::abs(errorAt(servo, master, localClock(), now)) < 5e-5);
    }
}

TEST_CASE("the path delay does not depend on the clocks", "[servo]") {
    // The clocks run 100 ppm apart, so within the window of 8 s the legs move
    // by 0.8 ms in opposite directions. The way itself takes 0.1 ms.
    Servo servo;
    servo.configure(0.5, 0.05);
    for (int i = 0; i < 100; ++i) {
        exchange(servo, 5000.0 + i * kInterval, 1e-4, 1e-4, 1e-4);
    }
    CHECK(std::chrono::duration<double>(servo.pathDelay()).count() == Catch::Approx(1e-4).margin(1e-6));
}
