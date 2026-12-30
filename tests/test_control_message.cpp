#include "control_message.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace control;
using asio::ip::make_address;
using asio::ip::udp;

namespace {

SenderAnnounce sampleSender() {
    return {
        .id = 0x0102030405060708,
        .audio = udp::endpoint{make_address("239.255.0.1"), 12345},
        .clock = udp::endpoint{make_address("239.255.0.2"), 12346},
        .sampleRate = 44100,
        .channels = 2,
        .latencyUs = 100000,
        .name = "Wohnzimmer Süd",
    };
}

}  // namespace

TEST_CASE("control messages survive the round trip", "[control]") {
    const Message messages[] = {
        sampleSender(),
        ReceiverAnnounce{.state = ReceiverState::Playing, .volume = 40, .muted = true, .outputLatencyUs = 23500,
                         .name = "kitchen", .sender = "studio"},
        ReceiverAnnounce{.name = "bath"},
        SetLevel{.level = {.volume = 0}, .target = "kitchen"},
        SetLevel{.level = {.volume = 100, .muted = false}, .target = "kitchen"},
        SetLevel{.level = {.muted = true}, .target = "kitchen"},
        SetLevel{.level = {}, .target = "kitchen"},
    };
    for (const Message& message : messages) {
        CAPTURE(message.index());
        const auto bytes = encode(message);
        REQUIRE(bytes.size() <= kMaxControlBytes);
        const auto parsed = decode(bytes);
        REQUIRE(parsed.has_value());
        REQUIRE(*parsed == message);
    }
}

TEST_CASE("the longest names fit", "[control]") {
    const std::string longest(kMaxNameBytes, 'x');
    const auto bytes = encode(ReceiverAnnounce{.name = longest, .sender = longest});
    REQUIRE(bytes.size() <= kMaxControlBytes);
    REQUIRE(decode(bytes).has_value());
}

TEST_CASE("a cut-off message is rejected at every length", "[control]") {
    const auto bytes = encode(sampleSender());
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        CAPTURE(n);
        REQUIRE_FALSE(decode(std::span{bytes}.first(n)).has_value());
    }
}

TEST_CASE("fields a later version appends are ignored", "[control]") {
    auto bytes = encode(sampleSender());
    bytes.insert(bytes.end(), {1, 2, 3});
    REQUIRE(decode(bytes) == Message{sampleSender()});
}

TEST_CASE("what makes no sense is rejected", "[control]") {
    auto bytes = encode(sampleSender());

    SECTION("magic") { bytes[0] ^= 1; }
    SECTION("version") { bytes[4] = 2; }
    SECTION("type") { bytes[5] = 4; }
    SECTION("an audio group that is no multicast address") { bytes[16] = 10; }
    SECTION("port 0") { bytes[20] = bytes[21] = 0; }
    SECTION("an escape sequence in the name") { bytes.back() = 0x1B; }
    SECTION("volume above 100") {
        bytes = encode(SetLevel{.level = {.volume = 50}, .target = "k"});
        bytes[9] = 101;
    }
    SECTION("no name") { bytes = encode(ReceiverAnnounce{}); }

    REQUIRE_FALSE(decode(bytes).has_value());
}
