#ifndef AUDIO_PACKET_H
#define AUDIO_PACKET_H

#include <cstddef>
#include <cstdint>
#include <optional>

namespace streaming {

/// Wire layout, big endian:
///
///   offset  size  field
///      0      4   magic       'PAUD'
///      4      1   version     protocol version
///      5      1   type        1 = audio, 2 = parity
///      6      1   sample      sample format: 1 = s16, little endian
///      7      1   channels    1 to 8, interleaved
///      8      4   session     new for every stream
///     12      4   seq         audio: packet counter; parity: first packet covered
///     16      4   frames      number of frames in the packet
///     20      4   sampleRate  nominal, Hz
///     24      8   t           presentation time of the first frame in ns;
///                             parity: XOR of the covered packets' times
///     32      1   group       parity: number of packets covered; audio: 0
///     33      1   stride      parity: distance between them in seq; audio: 0
///     34      2   reserved    0, ignored
///
/// `t` is master time: the sender's steady clock, which is also the clock-sync
/// master. It is when the packet's first frame should leave the receivers'
/// speakers, the same moment for every receiver.
///
/// Version 1 had the raw capture time in `t`; version 2 did not carry the
/// stream format, so every receiver had to be told the sample rate.

inline constexpr std::size_t kAudioPacketHeaderBytes    = 36;
inline constexpr std::uint32_t kAudioPacketHeaderMagic  = 0x50415544u;  // 'PAUD'
inline constexpr std::uint8_t kAudioPacketHeaderVersion = 3;

inline constexpr unsigned int kMaxChannels = 8;

/// The most audio one packet carries, in bytes: 480 frames of 8-channel s16.
inline constexpr std::size_t kMaxAudioPayload = 7680;

enum class PacketType : std::uint8_t { Audio = 1, Parity = 2 };
enum class SampleFormat : std::uint8_t { S16 = 1 };

/// What a receiver has to know to play a stream. Fixed within a session.
struct StreamFormat {
    std::uint32_t sampleRate = 0;
    std::uint8_t channels    = 0;
    SampleFormat sample      = SampleFormat::S16;

    [[nodiscard]] std::size_t bytesPerFrame() const noexcept {
        return channels * sizeof(std::int16_t);
    }

    friend bool operator==(const StreamFormat&, const StreamFormat&) = default;
};

struct AudioPacketHeader {
    std::uint8_t version    = kAudioPacketHeaderVersion;
    PacketType type         = PacketType::Audio;
    StreamFormat format     = {};
    std::uint32_t session   = 0;
    std::uint32_t seq       = 0;
    std::uint32_t frames    = 0;
    std::uint64_t t         = 0;
    std::uint8_t group      = 0;
    std::uint8_t stride     = 0;

    friend bool operator==(const AudioPacketHeader&, const AudioPacketHeader&) = default;
};

void encodeAudioPacketHeader(const AudioPacketHeader& header, std::uint8_t (&out)[kAudioPacketHeaderBytes]) noexcept;

/// Nothing if this is not a packet of ours, or one no receiver could play: an
/// unknown version, type or sample format, no frames, no rate, or a channel
/// count outside 1 to kMaxChannels.
[[nodiscard]] std::optional<AudioPacketHeader> decodeAudioPacketHeader(const std::uint8_t* data, std::size_t size) noexcept;

/// The protocol version of anything that starts like an audio packet, for
/// telling the user about a sender of another version.
[[nodiscard]] std::optional<std::uint8_t> audioPacketVersion(const std::uint8_t* data, std::size_t size) noexcept;

}   // namespace streaming

#endif  // AUDIO_PACKET_H
