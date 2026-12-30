#ifndef DEVICE_SELECT_H
#define DEVICE_SELECT_H

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Picks audio devices by name. An index depends on what is plugged in and may
// differ after every boot; a name stays.

struct DeviceMatch {
    std::optional<std::size_t> index;
    bool ambiguous = false;     // several names contain the wanted one
};

// The device with exactly this name, or else the only one whose name contains
// it, ignoring case. Ambiguity is reported rather than guessed.
[[nodiscard]] inline DeviceMatch matchDevice(const std::vector<std::string>& names, std::string_view wanted) {
    if (wanted.empty()) {
        return {};
    }
    if (const auto exact = std::find(names.begin(), names.end(), wanted); exact != names.end()) {
        return {.index = static_cast<std::size_t>(exact - names.begin())};
    }

    const auto sameLetter = [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    };
    DeviceMatch match;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::string& name = names[i];
        if (std::search(name.begin(), name.end(), wanted.begin(), wanted.end(), sameLetter) == name.end()) {
            continue;
        }
        if (match.index) {
            return {.index = std::nullopt, .ambiguous = true};
        }
        match.index = i;
    }
    return match;
}

#endif  // DEVICE_SELECT_H
