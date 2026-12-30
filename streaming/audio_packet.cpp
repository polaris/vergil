#include "audio_packet.h"

#include "byte_order.h"

namespace streaming {

namespace {

constexpr std::size_t kOffMagic      =  0;
constexpr std::size_t kOffVersion    =  4;
constexpr std::size_t kOffType       =  5;
constexpr std::size_t kOffSample     =  6;
constexpr std::size_t kOffChannels   =  7;
constexpr std::size_t kOffSession    =  8;
constexpr std::size_t kOffSeq        = 12;
constexpr std::size_t kOffFrames     = 16;
constexpr std::size_t kOffSampleRate = 20;
constexpr std::size_t kOffT          = 24;
constexpr std::size_t kOffGroup      = 32;
constexpr std::size_t kOffStride     = 33;
constexpr std::size_t kOffReserved   = 34;

static_assert(kOffReserved + 2 == kAudioPacketHeaderBytes, "layout and kAudioPacketHeaderBytes disagree");

bool knownType(std::uint8_t v) noexcept {
    return v == static_cast<std::uint8_t>(PacketType::Audio)
        || v == static_cast<std::uint8_t>(PacketType::Parity);
}

}   // namespace

void encodeAudioPacketHeader(const AudioPacketHeader& header, std::uint8_t (&out)[kAudioPacketHeaderBytes]) noexcept {
    put_u32(out + kOffMagic, kAudioPacketHeaderMagic);
    out[kOffVersion]  = header.version;
    out[kOffType]     = static_cast<std::uint8_t>(header.type);
    out[kOffSample]   = static_cast<std::uint8_t>(header.format.sample);
    out[kOffChannels] = header.format.channels;
    put_u32(out + kOffSession,    header.session);
    put_u32(out + kOffSeq,        header.seq);
    put_u32(out + kOffFrames,     header.frames);
    put_u32(out + kOffSampleRate, header.format.sampleRate);
    put_u64(out + kOffT,          header.t);
    out[kOffGroup]        = header.group;
    out[kOffStride]       = header.stride;
    out[kOffReserved]     = 0;
    out[kOffReserved + 1] = 0;
}

std::optional<AudioPacketHeader> decodeAudioPacketHeader(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size < kAudioPacketHeaderBytes) return std::nullopt;
    if (audioPacketVersion(data, size) != kAudioPacketHeaderVersion) return std::nullopt;
    if (!knownType(data[kOffType])) return std::nullopt;
    if (data[kOffSample] != static_cast<std::uint8_t>(SampleFormat::S16)) return std::nullopt;

    const AudioPacketHeader header{
        .version  = data[kOffVersion],
        .type     = static_cast<PacketType>(data[kOffType]),
        .format   = {
            .sampleRate = get_u32(data + kOffSampleRate),
            .channels   = data[kOffChannels],
            .sample     = SampleFormat::S16,
        },
        .session  = get_u32(data + kOffSession),
        .seq      = get_u32(data + kOffSeq),
        .frames   = get_u32(data + kOffFrames),
        .t        = get_u64(data + kOffT),
        .group    = data[kOffGroup],
        .stride   = data[kOffStride],
    };
    if (header.frames == 0 || header.format.sampleRate == 0
        || header.format.channels == 0 || header.format.channels > kMaxChannels) {
        return std::nullopt;
    }
    return header;
}

std::optional<std::uint8_t> audioPacketVersion(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size <= kOffVersion || get_u32(data + kOffMagic) != kAudioPacketHeaderMagic) {
        return std::nullopt;
    }
    return data[kOffVersion];
}

}   // namespace streaming
