#ifndef CONTROL_MESSAGE_H
#define CONTROL_MESSAGE_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <asio/ip/udp.hpp>

#include "audio_packet.h"

// How senders, receivers and vergil-ctl find and talk to each other: small
// messages to one multicast group. Senders and receivers announce themselves
// once per second; nothing is acknowledged, but a receiver announces itself
// right after a change, which shows that it got the message.
//
// There is no authentication: whoever is on the network can change volumes.
namespace control {

inline constexpr std::string_view kControlGroup = "239.255.0.3";
inline constexpr unsigned short kControlPort = 12347;

/// Wire layout, big endian. Every message starts with
///
///   offset  size  field
///      0      4   magic      'VCTL'
///      4      1   version    1
///      5      1   type       the index in Message, plus one
///      6      2   reserved   0, ignored
///
/// followed by the fields of its type in the order given below. Strings are a
/// length byte and that many bytes of UTF-8. Bytes after the last field are
/// ignored, so later versions can add some.
inline constexpr std::uint32_t kControlMagic  = 0x5643544Cu;    // 'VCTL'
inline constexpr std::uint8_t kControlVersion = 1;

inline constexpr std::size_t kMaxNameBytes = 63;
inline constexpr std::size_t kMaxControlBytes = 256;
inline constexpr std::uint8_t kMaxVolume = 100;

/// id u64, audio address u32 and port u16, clock address u32 and port u16,
/// sample rate u32, channels u8, latency u32, name.
struct SenderAnnounce {
    std::uint64_t id = 0;               // of this run, to tell two senders of one name apart
    asio::ip::udp::endpoint audio;      // the groups the stream and its clock sync use
    asio::ip::udp::endpoint clock;
    std::uint32_t sampleRate = 0;
    std::uint8_t channels = 0;
    std::uint32_t latencyUs = 0;        // capture to speaker
    std::string name = {};

    friend bool operator==(const SenderAnnounce&, const SenderAnnounce&) = default;
};

enum class ReceiverState : std::uint8_t { Waiting = 0, Playing = 1 };

/// state u8, volume u8, muted u8, output latency u32, name, sender.
struct ReceiverAnnounce {
    ReceiverState state = ReceiverState::Waiting;
    std::uint8_t volume = kMaxVolume;   // percent
    bool muted = false;
    std::uint32_t outputLatencyUs = 0;  // what the receiver is configured to assume
    std::string name = {};
    std::string sender = {};            // whose stream it plays, if known

    friend bool operator==(const ReceiverAnnounce&, const ReceiverAnnounce&) = default;
};

/// What to change about a receiver's level; the rest stays.
struct Level {
    std::optional<std::uint8_t> volume = std::nullopt;
    std::optional<bool> muted = std::nullopt;

    friend bool operator==(const Level&, const Level&) = default;
};

/// flags u8 (1: volume is set, 2: muted is set, 4: muted), volume u8, target.
struct SetLevel {
    Level level = {};
    std::string target = {};            // the receiver's name

    friend bool operator==(const SetLevel&, const SetLevel&) = default;
};

using Message = std::variant<SenderAnnounce, ReceiverAnnounce, SetLevel>;

/// Names end up on other people's terminals: 1 to kMaxNameBytes bytes, no
/// control characters.
[[nodiscard]] bool validName(std::string_view name) noexcept;

[[nodiscard]] std::vector<std::uint8_t> encode(const Message& message);

/// Nothing if this is not a well-formed message of a version and type we know.
[[nodiscard]] std::optional<Message> decode(std::span<const std::uint8_t> datagram);

}  // namespace control

#endif  // CONTROL_MESSAGE_H
