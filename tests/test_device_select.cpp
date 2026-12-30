#include "device_select.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("devices are found by name or by an unambiguous part of it", "[device_select]") {
    const std::vector<std::string> names{"Built-in Output", "USB DAC", "USB DAC Pro", "HDMI 1"};

    REQUIRE(matchDevice(names, "hdmi").index == 3u);
    REQUIRE(matchDevice(names, "DAC Pro").index == 2u);

    // The exact name wins over a longer one that contains it.
    REQUIRE(matchDevice(names, "USB DAC").index == 1u);
}

TEST_CASE("an ambiguous or unknown name finds nothing", "[device_select]") {
    const std::vector<std::string> names{"USB DAC", "USB DAC Pro"};

    const DeviceMatch several = matchDevice(names, "usb");
    REQUIRE_FALSE(several.index.has_value());
    REQUIRE(several.ambiguous);

    for (const char* wanted : {"HDMI", ""}) {
        const DeviceMatch none = matchDevice(names, wanted);
        REQUIRE_FALSE(none.index.has_value());
        REQUIRE_FALSE(none.ambiguous);
    }
}
