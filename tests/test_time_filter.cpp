#include "stream_defaults.h"
#include "time_filter.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <random>

using Catch::Approx;

namespace {

constexpr double   kNominalRate     = 48000.0;
constexpr ma_uint32 kFramesPerPeriod = 480;          // 10 ms
constexpr double   kNominalPeriod   = static_cast<double>(kFramesPerPeriod) / kNominalRate;
constexpr double   kBandwidth       = 0.5;           // Hz

TimeFilter makeFilter(double startTime = 100.0) {
    TimeFilter filter;
    filter.configure(kBandwidth, kFramesPerPeriod, kNominalRate);
    filter.reset(startTime);
    return filter;
}

// The filter as the programs run it: 5 ms periods, and a fast start.
constexpr double kPeriod = 240 / kNominalRate;

TimeFilter makeStartingFilter() {
    TimeFilter filter;
    filter.configure(streaming::kBandwidth, 240, kNominalRate, streaming::kStartBandwidth, streaming::kStartSeconds);
    filter.reset(0.0);
    return filter;
}

// A host that pauses again and again. The callbacks due meanwhile run when it
// goes on.
struct BusyHost {
    using Seconds = std::uniform_real_distribution<double>;

    // When the callback due at `due` runs. To be asked in their order.
    double runs(double due) {
        while (due >= goesOn) {
            stops = goesOn + run(rng);
            goesOn = stops + pause(rng);
        }
        return due >= stops ? goesOn : due;
    }

    std::mt19937 rng;
    Seconds pause, run;
    double stops = 0.0, goesOn = 0.0;       // the pause at hand, or the next one
};

// The line of a device that asks for more than a callback's worth of audio at a
// time, so that several callbacks run at the same moment.
struct LineOfGroups {
    explicit LineOfGroups(int deviceFrames) {
        TimeFilter filter = makeStartingFilter();
        double sum = 0.0, lowest = 1.0, highest = -1.0;
        constexpr int kSettled = 800, kCount = 6000;        // 4 s, 30 s
        for (int i = 1; i <= kCount; ++i) {
            const double called = (i * 240 / deviceFrames) * deviceFrames / kNominalRate;
            filter.update(called);
            if (filter.lost()) {
                filter.reset(called);
                lastReset = i * kPeriod;
            }
            if (i > kSettled) {
                const double line = filter.time() - i * kPeriod;
                lowest = std::min(lowest, line);
                highest = std::max(highest, line);
                sum += filter.time() - called;
            }
        }
        range = highest - lowest;
        middle = sum / (kCount - kSettled);
    }

    double range, middle;       // seconds; of the line, and between it and the callbacks
    double lastReset = 0.0;
};

}  // namespace

TEST_CASE("a filter is not ready until it is reset", "[time_filter]") {
    TimeFilter filter;
    REQUIRE_FALSE(filter.ready());

    filter.configure(kBandwidth, kFramesPerPeriod, kNominalRate);
    REQUIRE_FALSE(filter.ready());

    filter.reset(0.0);
    REQUIRE(filter.ready());

    filter.invalidate();
    REQUIRE_FALSE(filter.ready());
}

TEST_CASE("reset starts from the nominal period", "[time_filter]") {
    constexpr double kStart = 100.0;
    TimeFilter filter = makeFilter(kStart);

    REQUIRE(filter.time() == Approx(kStart));
    REQUIRE(filter.frame() == 0);
    REQUIRE(filter.period() == Approx(kNominalPeriod));
    REQUIRE(filter.rate() == Approx(kNominalRate));
    REQUIRE(filter.error() == Approx(0.0));
    REQUIRE(filter.framesPerPeriod() == kFramesPerPeriod);
}

TEST_CASE("a perfectly nominal clock leaves the estimate alone", "[time_filter]") {
    constexpr double kStart = 100.0;
    TimeFilter filter = makeFilter(kStart);

    for (int i = 1; i <= 100; ++i) {
        filter.update(kStart + static_cast<double>(i) * kNominalPeriod);
        REQUIRE(filter.error() == Approx(0.0).margin(1e-12));
    }

    REQUIRE(filter.period() == Approx(kNominalPeriod).margin(1e-12));
    REQUIRE(filter.rate() == Approx(kNominalRate).margin(1e-6));
}

TEST_CASE("update advances the frame counter by one period", "[time_filter]") {
    constexpr double kStart = 0.0;
    TimeFilter filter = makeFilter(kStart);

    for (std::uint64_t i = 1; i <= 10; ++i) {
        filter.update(kStart + static_cast<double>(i) * kNominalPeriod);
        REQUIRE(filter.frame() == i * kFramesPerPeriod);
    }
}

TEST_CASE("skip accounts for missed periods", "[time_filter]") {
    constexpr double kStart = 0.0;
    constexpr std::uint32_t kMissing = 3;

    TimeFilter filter = makeFilter(kStart);
    filter.update(kStart + kNominalPeriod);

    const std::uint64_t frameBefore = filter.frame();
    const double periodBefore = filter.period();

    filter.skip(kMissing);
    REQUIRE(filter.period() == Approx(periodBefore));

    // The gap shows up on the next real callback: the frame counter has moved
    // on by the missed periods plus this one, and the filter has not treated
    // the long gap as a timing error.
    filter.update(kStart + static_cast<double>(2 + kMissing) * kNominalPeriod);

    REQUIRE(filter.frame() == frameBefore + (kMissing + 1) * kFramesPerPeriod);
    REQUIRE(filter.error() == Approx(0.0).margin(1e-12));
    REQUIRE(filter.period() == Approx(periodBefore).margin(1e-12));
}

TEST_CASE("the filter converges on a clock running off nominal", "[time_filter]") {
    constexpr double kTrueRate = 48000.5;               // 10 ppm fast
    constexpr double kTruePeriod = static_cast<double>(kFramesPerPeriod) / kTrueRate;
    constexpr double kStart = 100.0;

    TimeFilter filter = makeFilter(kStart);

    // The first callback already sees the mismatch.
    filter.update(kStart + kTruePeriod);
    const double firstError = std::abs(filter.error());
    REQUIRE(firstError > 0.0);

    for (int i = 2; i <= 2000; ++i) {  // 20 s at 10 ms
        filter.update(kStart + static_cast<double>(i) * kTruePeriod);
    }

    REQUIRE(filter.rate() == Approx(kTrueRate).margin(0.05));
    REQUIRE(filter.period() == Approx(kTruePeriod).margin(1e-9));
    REQUIRE(std::abs(filter.error()) < firstError);
    REQUIRE(std::abs(filter.error()) < 1e-6);
}

TEST_CASE("a fast start settles sooner, then runs at the bandwidth", "[time_filter]") {
    // The true period is 0.1% longer than nominal.
    const double truePeriod = kNominalPeriod * 1.001;

    TimeFilter fast, plain;
    fast.configure(kBandwidth, kFramesPerPeriod, kNominalRate, 5.0, 1.0);
    plain.configure(kBandwidth, kFramesPerPeriod, kNominalRate);
    fast.reset(0.0);
    plain.reset(0.0);
    for (int i = 1; i <= 100; ++i) {        // one second
        fast.update(i * truePeriod);
        plain.update(i * truePeriod);
    }
    REQUIRE(std::abs(fast.period() - truePeriod) < 0.1 * std::abs(plain.period() - truePeriod));

    // Past the start, the same disturbance moves both by the same amount.
    for (int i = 101; i <= 2000; ++i) {
        fast.update(i * truePeriod);
        plain.update(i * truePeriod);
    }
    const double fastBefore = fast.period();
    const double plainBefore = plain.period();
    fast.update(2001 * truePeriod + 1e-3);
    plain.update(2001 * truePeriod + 1e-3);
    REQUIRE(fast.period() - fastBefore == Approx(plain.period() - plainBefore).epsilon(1e-6));
}

TEST_CASE("callbacks held up by a busy host do not bend the line", "[time_filter]") {
    // One stall of 300 ms: the callbacks it held up all run at once, then
    // everything is on time again.
    TimeFilter filter = makeStartingFilter();
    for (int i = 1; i <= 2000; ++i) {
        const double due = i * kPeriod;
        const bool held = due > 1.0 && due < 1.3;       // while the filter is still fast
        filter.update(held ? 1.3 : due);
        REQUIRE_FALSE(filter.lost());
        REQUIRE(filter.time() == Approx(due).margin(3e-3));
        REQUIRE(filter.rate() == Approx(kNominalRate).epsilon(TimeFilter::kMaxDeviation * 1.01));
    }
    REQUIRE(filter.rate() == Approx(kNominalRate).epsilon(1e-3));
}

TEST_CASE("a filter whose callbacks stay elsewhere is lost, until it is reset", "[time_filter]") {
    constexpr double kGap = 0.1;        // the device dropped 100 ms of audio
    TimeFilter filter = makeFilter(0.0);
    int updates = 0;
    for (int i = 1; i <= 100; ++i) {
        filter.update(i * kNominalPeriod);
    }
    for (int i = 101; !filter.lost(); ++i) {
        filter.update(i * kNominalPeriod + kGap);
        REQUIRE(++updates <= 7);        // kSteadySeconds, and one for rounding
    }
    filter.reset(200 * kNominalPeriod + kGap);
    REQUIRE_FALSE(filter.lost());
    filter.update(201 * kNominalPeriod + kGap);
    REQUIRE(filter.error() == Approx(0.0).margin(1e-9));
}

TEST_CASE("callbacks that stay elsewhere without keeping their distance are lost too", "[time_filter]") {
    constexpr double kGap = 0.1;
    TimeFilter filter = makeFilter(0.0);
    for (int i = 1; i <= 100; ++i) {
        filter.update(i * kNominalPeriod);
    }
    int updates = 0;
    for (int i = 101; !filter.lost(); ++i) {
        filter.update(i * kNominalPeriod + kGap + (i % 2 == 0 ? 0.015 : -0.015));
        REQUIRE(++updates <= 28);       // kLostSeconds
    }
    REQUIRE(updates >= 24);
}

TEST_CASE("a stall that is interrupted is still a stall", "[time_filter]") {
    // Held up for 300 ms, one callback runs, then the host is busy for another
    // 60 ms before the rest catches up.
    TimeFilter filter = makeStartingFilter();
    for (int i = 1; i <= 2000; ++i) {
        const double due = i * kPeriod;
        const bool first = i == 201;                    // due at 1.005 s
        const bool held = i > 201 && due < 1.36;
        filter.update(first ? 1.3 : held ? 1.36 : due);
        REQUIRE_FALSE(filter.lost());
        REQUIRE(filter.time() == Approx(due).margin(3e-3));
    }
}

TEST_CASE("late callbacks at any time of the start do not bend the line", "[time_filter]") {
    // One stall of 25 ms. The callbacks it holds up are less than an outlier
    // late, all but the first.
    for (int stall = 200; stall < 2000; stall += 7) {
        CAPTURE(stall);
        TimeFilter filter = makeStartingFilter();
        for (int i = 1; i <= 3000; ++i) {
            const double due = i * kPeriod;
            filter.update(i >= stall && i < stall + 5 ? (stall + 5) * kPeriod : due);
            REQUIRE(std::abs(filter.time() - due) < 2e-4);
        }
        REQUIRE(filter.rate() == Approx(kNominalRate).epsilon(1e-5));
    }
}

TEST_CASE("a host that is busy all the time does not hold the line back", "[time_filter]") {
    for (unsigned seed = 1; seed <= 20; ++seed) {
        CAPTURE(seed);
        BusyHost host{std::mt19937{seed}, BusyHost::Seconds{0.0, 0.1}, BusyHost::Seconds{0.0, 0.5}};
        TimeFilter filter = makeStartingFilter();
        for (int i = 1; i <= 6000; ++i) {
            const double due = i * kPeriod;
            filter.update(host.runs(due));
            REQUIRE_FALSE(filter.lost());
            REQUIRE(std::abs(filter.time() - due) < 1e-3);
        }
    }
}

TEST_CASE("a host that is late more often than not does not drag the line along", "[time_filter]") {
    // Now and then a callback is on time, and that says how late the others are.
    for (unsigned seed = 1; seed <= 20; ++seed) {
        CAPTURE(seed);
        BusyHost host{std::mt19937{seed}, BusyHost::Seconds{0.02, 0.1}, BusyHost::Seconds{0.001, 0.02}};
        TimeFilter filter = makeStartingFilter();
        for (int i = 1; i <= 4000; ++i) {
            const double due = i * kPeriod;
            filter.update(host.runs(due));
            REQUIRE_FALSE(filter.lost());
            REQUIRE(std::abs(filter.time() - due) < 4.5e-3);
        }
    }
}

TEST_CASE("a callback that is much too early says that the line is late", "[time_filter]") {
    // The first callback was held up for 30 ms, and the line began with it.
    TimeFilter filter = makeStartingFilter();
    filter.reset(6 * kPeriod);
    for (int i = 1; i <= 6; ++i) {
        filter.update(6 * kPeriod);
        REQUIRE_FALSE(filter.lost());
    }
    filter.update(7 * kPeriod);     // the first one on time
    REQUIRE(filter.lost());
}

TEST_CASE("a line that began with a late callback is soon where it belongs", "[time_filter]") {
    // Even if the host goes on being busy, so that the callbacks hardly ever
    // keep the same distance to the line for a while.
    for (unsigned seed = 1; seed <= 20; ++seed) {
        CAPTURE(seed);
        BusyHost host{std::mt19937{seed}, BusyHost::Seconds{0.005, 0.06}, BusyHost::Seconds{0.001, 0.02}};
        host.goesOn = 0.1;
        TimeFilter filter = makeStartingFilter();
        filter.reset(host.runs(0.0));
        for (int i = 1; i <= 4000; ++i) {
            const double due = i * kPeriod;
            const double called = host.runs(due);
            filter.update(called);
            if (filter.lost()) {
                filter.reset(called);
            }
            if (due > 1.0) {
                REQUIRE(std::abs(filter.time() - due) < 6e-3);
            }
        }
    }
}

TEST_CASE("a device that loses or skips a little audio is followed", "[time_filter]") {
    // Less than an outlier, so nobody will reset the filter. All callbacks are
    // off by as much from then on, and that is no accident of the host.
    for (const double gap : {0.01, -0.01}) {
        CAPTURE(gap);
        TimeFilter filter = makeStartingFilter();
        constexpr int kGapAt = 4000;
        for (int i = 1; i <= 3 * kGapAt; ++i) {
            const double due = i * kPeriod + (i > kGapAt ? gap : 0.0);
            filter.update(due);
            REQUIRE_FALSE(filter.lost());
            const double since = (i - kGapAt) * kPeriod;
            if (since > 3.0) {
                REQUIRE(std::abs(filter.time() - due) < (since > 20.0 ? 2e-4 : 3e-3));
            }
        }
    }
}

TEST_CASE("callbacks that run at the same moment count as one", "[time_filter]") {
    // The line runs through the middle of the groups, and is steady: with groups
    // of different sizes, up to kLateSeconds ahead of the middle.
    for (const int deviceFrames : {441, 480, 1024}) {
        CAPTURE(deviceFrames);
        const LineOfGroups line{deviceFrames};
        REQUIRE(line.lastReset == 0.0);
        REQUIRE(line.range < 1e-3);
        REQUIRE(line.middle < 1e-4);
        REQUIRE(line.middle > (deviceFrames % 240 == 0 ? -1e-4 : -TimeFilter::kLateSeconds - 1e-4));
    }
}

TEST_CASE("a device that asks for a lot of audio at a time has a line too", "[time_filter]") {
    // The last callbacks of a group run well before their time, but that does
    // not say that the line is late.
    for (const int deviceFrames : {2048, 4096}) {       // 43 ms, 85 ms
        CAPTURE(deviceFrames);
        const LineOfGroups line{deviceFrames};
        REQUIRE(line.lastReset < 0.5);
        REQUIRE(line.range < 0.01);
    }
}
