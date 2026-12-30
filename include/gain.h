#ifndef GAIN_H
#define GAIN_H

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

// A receiver's volume. Set on the control thread, applied on the audio thread.
//
// Loudness is perceived roughly logarithmically, so the gain is the cube of
// the volume: half the volume is 18 dB down, which sounds about right for the
// middle of a volume control. Changes ramp over 20 ms, since a jump clicks.
class Gain {
public:
    static constexpr double kRampSeconds = 0.020;       // from silence to full volume

    explicit Gain(unsigned int volume = 100)
    : volume_{volume} {
        updateTarget();
        current_ = target_.load(std::memory_order_relaxed);
    }

    // Control thread.
    void setVolume(unsigned int percent) {
        volume_ = std::min(percent, 100u);
        updateTarget();
    }
    void setMuted(bool muted) {
        muted_ = muted;
        updateTarget();
    }
    [[nodiscard]] unsigned int volume() const noexcept { return volume_; }
    [[nodiscard]] bool muted() const noexcept { return muted_; }

    // Before the audio thread runs: how long a ramp is in frames.
    void configure(unsigned int sampleRate) noexcept {
        step_ = static_cast<float>(1.0 / (kRampSeconds * sampleRate));
        current_ = target_.load(std::memory_order_relaxed);
    }

    // Audio thread. At full volume the samples stay untouched, bit by bit.
    void apply(std::int16_t* samples, std::size_t frames, std::size_t channels) noexcept {
        const float target = target_.load(std::memory_order_relaxed);
        if (current_ == target && target == 1.0f) {
            return;
        }
        for (std::size_t i = 0; i < frames; ++i) {
            current_ = current_ < target ? std::min(current_ + step_, target) : std::max(current_ - step_, target);
            for (std::size_t c = 0; c < channels; ++c, ++samples) {
                *samples = static_cast<std::int16_t>(std::lrint(static_cast<float>(*samples) * current_));
            }
        }
    }

private:
    void updateTarget() noexcept {
        const float x = static_cast<float>(volume_) / 100.0f;
        target_.store(muted_ ? 0.0f : x * x * x, std::memory_order_relaxed);
    }

    unsigned int volume_;           // control thread only
    bool muted_ = false;
    std::atomic<float> target_{1.0f};
    float current_ = 1.0f;          // audio thread only
    float step_ = 1.0f;
};

#endif  // GAIN_H
