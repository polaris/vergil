#ifndef FEC_H
#define FEC_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "audio_packet.h"

namespace streaming {

// Forward error correction: for every `group` packets the sender adds a
// parity packet, the XOR of the others. Any one of them that gets lost is the
// XOR of all the rest, so receivers repair it without asking the sender.
//
// Losses, over Wi-Fi above all, come in bursts. So the packets of a group are
// not neighbours but `stride` apart; that many groups run interleaved, and a
// burst of up to `stride` packets costs each group one at most. With group 4
// and stride 2:
//
//     packet     0  1  2  3  4  5  6  7  8     9
//     group A    x     x     x     x     A
//     group B       x     x     x     x        B
//
// A parity packet goes out right after the first packet of the next round, so
// that a burst does not take a packet and its own group's parity together.
// Receivers therefore wait up to group * stride packets for a repair: 40 ms
// here, which the latency has to have room for.
struct FecConfig {
    std::uint8_t group  = 0;    // packets per parity packet; 0: no parity
    std::uint8_t stride = 1;

    [[nodiscard]] bool enabled() const noexcept { return group > 0; }
    [[nodiscard]] std::uint32_t span() const noexcept { return std::uint32_t{group} * stride; }
};

// The most packets a group may spread over; receivers remember a few more.
inline constexpr std::uint32_t kMaxFecSpan = 48;

[[nodiscard]] constexpr bool validFec(std::uint32_t group, std::uint32_t stride) noexcept {
    return group >= 2 && stride >= 1 && group * stride <= kMaxFecSpan;
}

inline void xorInto(std::span<std::uint8_t> into, std::span<const std::uint8_t> from) noexcept {
    for (std::size_t i = 0; i < from.size(); ++i) {
        into[i] = static_cast<std::uint8_t>(into[i] ^ from[i]);
    }
}

// The sender's half, on the send thread.
class FecEncoder {
public:
    explicit FecEncoder(const FecConfig& config);

    // Takes note of an audio datagram that has just been sent. Returns the
    // parity datagram to send now, or nothing; valid until the next call.
    [[nodiscard]] std::span<const std::uint8_t> add(std::span<const std::uint8_t> datagram);

private:
    struct Lane {
        std::uint32_t block = 0;    // which round of `span` packets it is collecting
        std::uint32_t count = 0;
        std::uint64_t t = 0;
        std::vector<std::uint8_t> payload;
    };

    void restart(const AudioPacketHeader& header, std::size_t payloadBytes);
    [[nodiscard]] std::uint32_t firstOf(const Lane& lane) const noexcept;

    const FecConfig config_;
    std::vector<Lane> lanes_;
    AudioPacketHeader like_{};      // session, format and frames of the packets being collected
    std::size_t payloadBytes_ = 0;
    std::uint32_t base_ = 0;        // sequence number the rounds count from
    bool started_ = false;
    std::array<std::uint8_t, kAudioPacketHeaderBytes + kMaxAudioPayload> out_{};
};

}  // namespace streaming

#endif  // FEC_H
