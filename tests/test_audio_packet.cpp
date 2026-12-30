#include "audio_packet.h"

#include "byte_order.h"

#include <catch2/catch_test_macros.hpp>

#include <cstring>

using streaming::AudioPacketHeader;
using streaming::PacketType;
using streaming::SampleFormat;
using streaming::audioPacketVersion;
using streaming::kAudioPacketHeaderVersion;
using streaming::kAudioPacketHeaderBytes;
using streaming::kAudioPacketHeaderMagic;
using streaming::encodeAudioPacketHeader;
using streaming::decodeAudioPacketHeader;

/// Every field set to something distinctive, so a swapped offset shows up.
AudioPacketHeader sample() {
    return AudioPacketHeader{
        .version = kAudioPacketHeaderVersion,
        .type    = PacketType::Parity,
        .format  = {.sampleRate = 0xD1D2D3D4, .channels = 6, .sample = SampleFormat::S16},
        .session = 0xA1A2A3A4,
        .seq     = 0xB1B2B3B4,
        .frames  = 0xC1C2C3C4,
        .t       = 0x0102030405060708,
        .group   = 4,
        .stride  = 2,
    };
}

TEST_CASE("encode/decode round-trip of a header", "[wire][audio_packet]") {
    const AudioPacketHeader original = sample();

    std::uint8_t buf[kAudioPacketHeaderBytes]{};
    encodeAudioPacketHeader(original, buf);

    const auto parsed = decodeAudioPacketHeader(buf, sizeof buf);
    REQUIRE(parsed.has_value());
    REQUIRE(*parsed == original);
}

TEST_CASE("encodeAudioPacketHeader writes the documented wire layout", "[wire][audio_packet]") {
    const AudioPacketHeader header = sample();

    std::uint8_t buf[kAudioPacketHeaderBytes]{};
    encodeAudioPacketHeader(header, buf);

    REQUIRE(get_u32(buf + 0) == kAudioPacketHeaderMagic);
    REQUIRE(buf[0] == 'P');
    REQUIRE(buf[1] == 'A');
    REQUIRE(buf[2] == 'U');
    REQUIRE(buf[3] == 'D');
    REQUIRE(buf[4] == kAudioPacketHeaderVersion);
    REQUIRE(buf[5] == 2);       // parity
    REQUIRE(buf[6] == 1);       // s16
    REQUIRE(buf[7] == 6);       // channels
    REQUIRE(get_u32(buf +  8) == header.session);
    REQUIRE(get_u32(buf + 12) == header.seq);
    REQUIRE(get_u32(buf + 16) == header.frames);
    REQUIRE(get_u32(buf + 20) == header.format.sampleRate);
    REQUIRE(get_u64(buf + 24) == header.t);
    REQUIRE(buf[32] == 4);
    REQUIRE(buf[33] == 2);
    REQUIRE(buf[34] == 0);
    REQUIRE(buf[35] == 0);

    for (int i = 0; i < 8; ++i) {
        CAPTURE(i);
        REQUIRE(buf[24 + i] == i + 1);
    }
}

TEST_CASE("decodeAudioPacketHeader rejects malformed datagrams", "[wire][audio_packet]") {
    std::uint8_t buf[kAudioPacketHeaderBytes]{};
    encodeAudioPacketHeader(sample(), buf);

    SECTION("null data") {
        REQUIRE_FALSE(decodeAudioPacketHeader(nullptr, kAudioPacketHeaderBytes).has_value());
    }

    SECTION("wrong size") {
        REQUIRE_FALSE(decodeAudioPacketHeader(buf, 0).has_value());
        REQUIRE_FALSE(decodeAudioPacketHeader(buf, kAudioPacketHeaderBytes - 1).has_value());
    }

    SECTION("wrong magic") {
        buf[0] ^= 0xFF;
        REQUIRE_FALSE(decodeAudioPacketHeader(buf, kAudioPacketHeaderBytes).has_value());
    }

    SECTION("wrong version") {
        buf[4] = kAudioPacketHeaderVersion + 1;
        REQUIRE_FALSE(decodeAudioPacketHeader(buf, kAudioPacketHeaderBytes).has_value());
        buf[4] = 0;
        REQUIRE_FALSE(decodeAudioPacketHeader(buf, kAudioPacketHeaderBytes).has_value());
    }

    SECTION("a stream no receiver can play") {
        const auto rejects = [&buf](std::size_t offset, std::uint8_t value) {
            const std::uint8_t before = buf[offset];
            buf[offset] = value;
            const bool rejected = !decodeAudioPacketHeader(buf, kAudioPacketHeaderBytes).has_value();
            buf[offset] = before;
            return rejected;
        };
        REQUIRE(rejects(5, 0));         // type
        REQUIRE(rejects(5, 3));
        REQUIRE(rejects(6, 2));         // sample format
        REQUIRE(rejects(7, 0));         // channels
        REQUIRE(rejects(7, 9));
        std::memset(buf + 16, 0, 4);    // frames
        REQUIRE_FALSE(decodeAudioPacketHeader(buf, kAudioPacketHeaderBytes).has_value());
        encodeAudioPacketHeader(sample(), buf);
        std::memset(buf + 20, 0, 4);    // sample rate
        REQUIRE_FALSE(decodeAudioPacketHeader(buf, kAudioPacketHeaderBytes).has_value());
    }
}

TEST_CASE("audioPacketVersion recognises packets of other versions", "[wire][audio_packet]") {
    std::uint8_t buf[kAudioPacketHeaderBytes]{};
    encodeAudioPacketHeader(sample(), buf);
    REQUIRE(audioPacketVersion(buf, sizeof buf) == kAudioPacketHeaderVersion);
    buf[4] = 2;
    REQUIRE(audioPacketVersion(buf, 25) == 2);      // version 2's shorter header
    REQUIRE_FALSE(audioPacketVersion(buf, 4).has_value());
    buf[0] = 'X';
    REQUIRE_FALSE(audioPacketVersion(buf, sizeof buf).has_value());
}

TEST_CASE("decodeAudioPacketHeader accepts a header followed by payload", "[wire][audio_packet]") {
    std::uint8_t header[kAudioPacketHeaderBytes];
    encodeAudioPacketHeader(sample(), header);

    std::uint8_t buf[kAudioPacketHeaderBytes + 16]{};
    std::memcpy(buf, header, sizeof header);

    const auto parsed = decodeAudioPacketHeader(buf, sizeof buf);
    REQUIRE(parsed.has_value());
    REQUIRE(*parsed == sample());
}
