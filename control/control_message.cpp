#include "control_message.h"

#include <algorithm>

#include "byte_order.h"

namespace control {
namespace {

constexpr std::uint8_t kFlagVolume   = 1;
constexpr std::uint8_t kFlagSetMuted = 2;
constexpr std::uint8_t kFlagMuted    = 4;

class Writer {
public:
    void u8(std::uint8_t v) { bytes_.push_back(v); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v >> 8));
        u8(static_cast<std::uint8_t>(v));
    }
    void u32(std::uint32_t v) {
        std::uint8_t raw[4];
        put_u32(raw, v);
        bytes_.insert(bytes_.end(), std::begin(raw), std::end(raw));
    }
    void u64(std::uint64_t v) {
        std::uint8_t raw[8];
        put_u64(raw, v);
        bytes_.insert(bytes_.end(), std::begin(raw), std::end(raw));
    }
    void text(std::string_view s) {
        s = s.substr(0, kMaxNameBytes);
        u8(static_cast<std::uint8_t>(s.size()));
        bytes_.insert(bytes_.end(), s.begin(), s.end());
    }
    void endpoint(const asio::ip::udp::endpoint& e) {
        u32(e.address().to_v4().to_uint());
        u16(e.port());
    }

    [[nodiscard]] std::vector<std::uint8_t> take() { return std::move(bytes_); }

private:
    std::vector<std::uint8_t> bytes_;
};

// Reads past the end give zeros and mark the message as bad, so decoding can
// run straight through and check once.
class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> bytes) : rest_{bytes} {}

    std::uint8_t u8() {
        const std::uint8_t* p = take(1);
        return p ? p[0] : std::uint8_t{0};
    }
    std::uint16_t u16() {
        const std::uint8_t* p = take(2);
        return p ? static_cast<std::uint16_t>(p[0] << 8 | p[1]) : std::uint16_t{0};
    }
    std::uint32_t u32() {
        const std::uint8_t* p = take(4);
        return p ? get_u32(p) : 0u;
    }
    std::uint64_t u64() {
        const std::uint8_t* p = take(8);
        return p ? get_u64(p) : 0u;
    }
    std::string text() {
        const std::size_t size = u8();
        const std::uint8_t* p = take(size);
        return p ? std::string(reinterpret_cast<const char*>(p), size) : std::string{};
    }
    asio::ip::udp::endpoint endpoint() {
        const asio::ip::address_v4 address{u32()};
        return {address, u16()};
    }

    [[nodiscard]] bool good() const noexcept { return good_; }

private:
    const std::uint8_t* take(std::size_t n) {
        if (n > rest_.size()) {
            good_ = false;
            rest_ = {};
            return nullptr;
        }
        const std::uint8_t* p = rest_.data();
        rest_ = rest_.subspan(n);
        return p;
    }

    std::span<const std::uint8_t> rest_;
    bool good_ = true;
};

void write(Writer& out, const SenderAnnounce& m) {
    out.u64(m.id);
    out.endpoint(m.audio);
    out.endpoint(m.clock);
    out.u32(m.sampleRate);
    out.u8(m.channels);
    out.u32(m.latencyUs);
    out.text(m.name);
}

void write(Writer& out, const ReceiverAnnounce& m) {
    out.u8(static_cast<std::uint8_t>(m.state));
    out.u8(m.volume);
    out.u8(m.muted ? 1 : 0);
    out.u32(m.outputLatencyUs);
    out.text(m.name);
    out.text(m.sender);
}

void write(Writer& out, const SetLevel& m) {
    out.u8(static_cast<std::uint8_t>((m.level.volume ? kFlagVolume : 0)
                                     | (m.level.muted ? kFlagSetMuted : 0)
                                     | (m.level.muted.value_or(false) ? kFlagMuted : 0)));
    out.u8(m.level.volume.value_or(0));
    out.text(m.target);
}

std::optional<Message> readSender(Reader& in) {
    SenderAnnounce m;
    m.id = in.u64();
    m.audio = in.endpoint();
    m.clock = in.endpoint();
    m.sampleRate = in.u32();
    m.channels = in.u8();
    m.latencyUs = in.u32();
    m.name = in.text();
    // Receivers join these groups: nothing but a multicast group will do.
    const auto joinable = [](const asio::ip::udp::endpoint& e) { return e.address().is_multicast() && e.port() != 0; };
    if (!in.good() || !validName(m.name) || !joinable(m.audio) || !joinable(m.clock)) {
        return std::nullopt;
    }
    return m;
}

std::optional<Message> readReceiver(Reader& in) {
    ReceiverAnnounce m;
    const std::uint8_t state = in.u8();
    m.volume = in.u8();
    m.muted = in.u8() != 0;
    m.outputLatencyUs = in.u32();
    m.name = in.text();
    m.sender = in.text();
    if (!in.good() || state > static_cast<std::uint8_t>(ReceiverState::Playing) || m.volume > kMaxVolume
        || !validName(m.name) || (!m.sender.empty() && !validName(m.sender))) {
        return std::nullopt;
    }
    m.state = static_cast<ReceiverState>(state);
    return m;
}

std::optional<Message> readSetLevel(Reader& in) {
    SetLevel m;
    const std::uint8_t flags = in.u8();
    const std::uint8_t volume = in.u8();
    m.target = in.text();
    if (!in.good() || volume > kMaxVolume || !validName(m.target)) {
        return std::nullopt;
    }
    if (flags & kFlagVolume) {
        m.level.volume = volume;
    }
    if (flags & kFlagSetMuted) {
        m.level.muted = (flags & kFlagMuted) != 0;
    }
    return m;
}

}  // namespace

bool validName(std::string_view name) noexcept {
    return !name.empty() && name.size() <= kMaxNameBytes
        && std::none_of(name.begin(), name.end(), [](char c) {
               const auto byte = static_cast<unsigned char>(c);
               return byte < 0x20 || byte == 0x7F;
           });
}

std::vector<std::uint8_t> encode(const Message& message) {
    Writer out;
    out.u32(kControlMagic);
    out.u8(kControlVersion);
    out.u8(static_cast<std::uint8_t>(message.index() + 1));
    out.u16(0);
    std::visit([&out](const auto& m) { write(out, m); }, message);
    return out.take();
}

std::optional<Message> decode(std::span<const std::uint8_t> datagram) {
    Reader in{datagram};
    const std::uint32_t magic = in.u32();
    const std::uint8_t version = in.u8();
    const std::uint8_t type = in.u8();
    (void)in.u16();
    if (!in.good() || magic != kControlMagic || version != kControlVersion) {
        return std::nullopt;
    }
    switch (type) {
        case 1:  return readSender(in);
        case 2:  return readReceiver(in);
        case 3:  return readSetLevel(in);
        default: return std::nullopt;
    }
}

}  // namespace control
