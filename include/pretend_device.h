#ifndef PRETEND_DEVICE_H
#define PRETEND_DEVICE_H

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

#include "thread_priority.h"

// Stands in for an audio device in tests without hardware: calls back once
// per period from a thread of its own, on schedule. Its clock may run fast or
// slow by some ppm, as those of real devices do; the rate loop has to follow.
//
// miniaudio's own null device hands out callbacks in bursts of up to 50 ms,
// too coarse to measure synchronization with.
class PretendDevice {
public:
    ~PretendDevice() { stop(); }

    void start(unsigned int periodFrames, unsigned int sampleRate, double driftPpm, std::function<void()> callback) {
        const std::chrono::duration<double> period{periodFrames / (sampleRate * (1.0 + driftPpm * 1e-6))};
        running_.store(true, std::memory_order_relaxed);
        thread_ = std::thread([this, period, callback = std::move(callback)] {
            const auto nominal = std::chrono::duration_cast<std::chrono::nanoseconds>(period);
            (void)rt::makeCurrentThreadRealtime(nominal, nominal / 4);
            const auto origin = std::chrono::steady_clock::now();
            // Counted from the origin, so rounding does not add up to a drift.
            for (std::uint64_t n = 1; running_.load(std::memory_order_relaxed); ++n) {
                std::this_thread::sleep_until(origin + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    period * static_cast<double>(n)));
                callback();
            }
        });
    }

    // Returns once the thread is no longer in the callback.
    void stop() {
        running_.store(false, std::memory_order_relaxed);
        if (thread_.joinable()) {
            thread_.join();
        }
    }

private:
    std::atomic<bool> running_{false};
    std::thread thread_;
};

#endif  // PRETEND_DEVICE_H
