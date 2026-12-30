#ifndef AUDIO_CONTEXT_H
#define AUDIO_CONTEXT_H

#include <miniaudio.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "device_select.h"

// Pretend devices in place of the real ones, see pretend_device.h.
struct SilentAudio {
    bool enabled = false;
    double driftPpm = 0.0;      // how fast the pretend devices' clock runs
};

class AudioContext {
public:
    AudioContext() = default;
    ~AudioContext() { uninit(); }

    AudioContext(const AudioContext&) = delete;
    AudioContext& operator=(const AudioContext&) = delete;

    // With `silent`, there is only a pretend device in each direction, which
    // keeps time, captures silence and plays nothing.
    bool init(const SilentAudio& silent = {}) {
        if (initialised_) {
            return false;
        }
        silent_ = silent;
        if (silent_.enabled) {
            constexpr char kName[] = "Silent device";
            std::copy(std::begin(kName), std::end(kName), silentInfo_.name);
            silentInfo_.isDefault = MA_TRUE;
            playbackInfos_ = captureInfos_ = &silentInfo_;
            playbackCount_ = captureCount_ = 1;
            return true;
        }
        if (ma_context_init(nullptr, 0, nullptr, &context_) != MA_SUCCESS) {
            return false;
        }
        initialised_ = true;

        if (ma_context_get_devices(&context_, &playbackInfos_, &playbackCount_, &captureInfos_, &captureCount_) != MA_SUCCESS) {
            uninit();
            return false;
        }
        return true;
    }

    bool isInitialised() const {
        return initialised_;
    }

    ma_uint32 playbackCount() const {
        return playbackCount_;
    }

    ma_uint32 captureCount() const {
        return captureCount_;
    }

    const ma_device_info& playbackInfo(ma_uint32 index) const {
        return playbackInfos_[index];
    }

    const ma_device_info& captureInfo(ma_uint32 index) const {
        return captureInfos_[index];
    }

    // The device to use: the one with this index or name, or the default one if
    // neither is given. Explains on `err` why there is none.
    std::optional<ma_uint32> selectPlayback(std::optional<ma_uint32> index, const std::string& name, std::ostream& err) const {
        return select(playbackInfos_, playbackCount_, index, name, "output", err);
    }

    std::optional<ma_uint32> selectCapture(std::optional<ma_uint32> index, const std::string& name, std::ostream& err) const {
        return select(captureInfos_, captureCount_, index, name, "input", err);
    }

    void printPlayback(std::ostream& out) const { print(playbackInfos_, playbackCount_, out); }
    void printCapture(std::ostream& out) const { print(captureInfos_, captureCount_, out); }

    const SilentAudio& silent() const {
        return silent_;
    }

    ma_context* handle() {
        return &context_;
    }

private:
    static void print(const ma_device_info* infos, ma_uint32 count, std::ostream& out) {
        for (ma_uint32 i = 0; i < count; ++i) {
            out << i << " - " << infos[i].name << (infos[i].isDefault ? " (default)" : "") << "\n";
        }
    }

    static std::optional<ma_uint32> select(const ma_device_info* infos, ma_uint32 count, std::optional<ma_uint32> index,
                                           const std::string& name, const char* kind, std::ostream& err) {
        if (count == 0) {
            err << "No audio " << kind << " devices available\n";
            return std::nullopt;
        }
        if (index) {
            if (*index < count) {
                return index;
            }
            err << "No audio " << kind << " device with index " << *index << "\n";
            return std::nullopt;
        }
        if (!name.empty()) {
            const std::vector<std::string> names = namesOf(infos, count);
            const DeviceMatch match = matchDevice(names, name);
            if (match.index) {
                return static_cast<ma_uint32>(*match.index);
            }
            err << (match.ambiguous ? "More than one audio " : "No audio ") << kind << " device matches \"" << name
                << "\"; there are:\n";
            print(infos, count, err);
            return std::nullopt;
        }
        for (ma_uint32 i = 0; i < count; ++i) {
            if (infos[i].isDefault) {
                return i;
            }
        }
        return 0;
    }

    static std::vector<std::string> namesOf(const ma_device_info* infos, ma_uint32 count) {
        std::vector<std::string> names;
        names.reserve(count);
        for (ma_uint32 i = 0; i < count; ++i) {
            names.emplace_back(infos[i].name);
        }
        return names;
    }

    void uninit() {
        if (!initialised_) {
            return;
        }

        ma_context_uninit(&context_);
        initialised_ = false;
        playbackInfos_ = nullptr;
        captureInfos_ = nullptr;
        playbackCount_ = 0;
        captureCount_ = 0;
    }

    ma_context context_{};
    SilentAudio silent_;
    ma_device_info silentInfo_{};
    ma_device_info* playbackInfos_ = nullptr;
    ma_device_info* captureInfos_  = nullptr;
    ma_uint32 playbackCount_ = 0;
    ma_uint32 captureCount_ = 0;
    bool initialised_ = false;
};

#endif  // AUDIO_CONTEXT_H
