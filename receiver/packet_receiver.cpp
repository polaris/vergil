#include "packet_receiver.h"

#include <span>

#include <asio/buffer.hpp>
#include <asio/error.hpp>

#include "clock_sync.h"

PacketReceiver::PacketReceiver(asio::ip::udp::socket& rx, StreamAssembler& assembler, ReceiveStats& stats,
                               const clocksync::ClockSync& clock)
: rx_{rx}
, assembler_{assembler}
, stats_{stats}
, clock_{clock} {
}

void PacketReceiver::start() {
    arm();
}

void PacketReceiver::stop() {
    stopping_ = true;
    asio::error_code ignored;
    rx_.close(ignored);
}

void PacketReceiver::arm() {
    rx_.async_receive(asio::buffer(buf_),
        [this](const asio::error_code& ec, std::size_t n) { onReceive(ec, n); });
}

void PacketReceiver::onReceive(const asio::error_code& ec, std::size_t n) {
    if (stopping_ || ec == asio::error::operation_aborted) {
        return;
    }
    if (ec) {
        ++stats_.receiveErrors;
        stats_.lastReceiveError = ec;
    } else {
        assembler_.onDatagram(std::span{buf_}.first(n), std::chrono::steady_clock::now(), clock_.mapping());
    }
    // Last: arming may read the next datagram into the buffer right away.
    arm();
}
