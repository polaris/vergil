#include "control_client.h"

#include <catch2/catch_test_macros.hpp>

// What does not need a network. The channel itself runs in tools/smoke_test.py.

using namespace control;

TEST_CASE("an announcement confirms only what was asked for", "[control]") {
    const ReceiverAnnounce receiver{.volume = 40, .muted = true, .name = "kitchen", .sender = {}};
    REQUIRE(hasLevel(receiver, {.volume = 40}));
    REQUIRE(hasLevel(receiver, {.muted = true}));
    REQUIRE(hasLevel(receiver, {.volume = 40, .muted = true}));
    REQUIRE_FALSE(hasLevel(receiver, {.volume = 41}));
    REQUIRE_FALSE(hasLevel(receiver, {.volume = 40, .muted = false}));
}

TEST_CASE("the default name can be announced", "[control]") {
    REQUIRE(validName(defaultName()));
    REQUIRE(defaultName().find('.') == std::string::npos);
}
