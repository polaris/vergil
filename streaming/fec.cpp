#include "fec.h"

#include <algorithm>
#include <cstring>

namespace streaming {

FecEncoder::FecEncoder(const FecConfig& config)
: config_{config}
, lanes_(config.enabled() ? config.stride : 0) {
    for (Lane& lane : lanes_) {
        lane.payload.reserve(kMaxAudioPayload);
    }
}

std::span<const std::uint8_t> FecEncoder::add(std::span<const std::uint8_t> datagram) {
    const auto header = decodeAudioPacketHeader(datagram.data(), datagram.size());
    if (!config_.enabled() || !header || header->type != PacketType::Audio) {
        return {};
    }
    const auto payload = datagram.subspan(kAudioPacketHeaderBytes);
    if (!started_ || header->session != like_.session || header->frames != like_.frames
        || header->format != like_.format || payload.size() != payloadBytes_) {
        restart(*header, payload.size());
    }

    const std::uint32_t index = header->seq - base_;
    const std::uint32_t block = index / config_.span();
    Lane& lane = lanes_[index % config_.stride];

    std::span<const std::uint8_t> parity;
    if (lane.count == 0 || lane.block != block) {
        // The first packet of the next round. A group the sender itself had to
        // drop a packet from is incomplete, and gets no parity.
        if (lane.count == config_.group) {
            AudioPacketHeader out = like_;
            out.type = PacketType::Parity;
            out.seq = firstOf(lane);
            out.t = lane.t;
            out.group = config_.group;
            out.stride = config_.stride;
            std::uint8_t encoded[kAudioPacketHeaderBytes];
            encodeAudioPacketHeader(out, encoded);
            std::memcpy(out_.data(), encoded, kAudioPacketHeaderBytes);
            std::memcpy(out_.data() + kAudioPacketHeaderBytes, lane.payload.data(), payloadBytes_);
            parity = std::span{out_}.first(kAudioPacketHeaderBytes + payloadBytes_);
        }
        lane.block = block;
        lane.count = 0;
        lane.t = 0;
        std::fill(lane.payload.begin(), lane.payload.end(), std::uint8_t{0});
    }

    xorInto(lane.payload, payload);
    lane.t ^= header->t;
    ++lane.count;
    return parity;
}

void FecEncoder::restart(const AudioPacketHeader& header, std::size_t payloadBytes) {
    like_ = header;
    payloadBytes_ = std::min(payloadBytes, kMaxAudioPayload);
    base_ = header.seq;
    started_ = true;
    for (Lane& lane : lanes_) {
        lane.count = 0;
        lane.payload.assign(payloadBytes_, 0);
    }
}

// Sequence number of the first packet in the lane's group.
std::uint32_t FecEncoder::firstOf(const Lane& lane) const noexcept {
    const auto index = static_cast<std::uint32_t>(&lane - lanes_.data());
    return base_ + lane.block * config_.span() + index;
}

}  // namespace streaming
