#ifndef PACKET_RECEIVER_H
#define PACKET_RECEIVER_H

#include <array>
#include <chrono>
#include <cstdint>

#include <asio/error_code.hpp>
#include <asio/ip/udp.hpp>

#include "stream_assembler.h"

namespace clocksync { class ClockSync; }

// Reads the audio group's socket and feeds the assembler. Lives on the
// receive thread; only the constructor runs elsewhere, before the thread does.
class PacketReceiver {
public:
    PacketReceiver(asio::ip::udp::socket& rx, StreamAssembler& assembler, ReceiveStats& stats,
                   const clocksync::ClockSync& clock);

    PacketReceiver(const PacketReceiver&) = delete;
    PacketReceiver& operator=(const PacketReceiver&) = delete;

    void start();
    void stop();

private:
    void arm();
    void onReceive(const asio::error_code& ec, std::size_t n);

    asio::ip::udp::socket& rx_;
    StreamAssembler& assembler_;
    ReceiveStats& stats_;
    const clocksync::ClockSync& clock_;
    bool stopping_ = false;

    std::array<std::uint8_t, 8192> buf_;    // last, so the hot members share cache lines
};

#endif  // PACKET_RECEIVER_H
