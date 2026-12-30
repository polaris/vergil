#include "format_probe.h"

#include <array>
#include <cstdint>
#include <functional>
#include <iostream>

#include <asio/buffer.hpp>
#include <asio/steady_timer.hpp>

std::optional<streaming::StreamFormat> waitForFormat(
    ControlLoop& loop, const StreamSource& source, std::optional<std::chrono::steady_clock::duration> timeout) {
    asio::ip::udp::socket socket{loop.io()};
    net::configureReceiver(socket, source.audio, source.iface);

    std::optional<streaming::StreamFormat> format;
    std::array<std::uint8_t, 8192> buffer;
    bool reportedVersion = false;

    std::function<void()> receive = [&] {
        socket.async_receive(asio::buffer(buffer), [&](const asio::error_code& ec, std::size_t n) {
            // Not only operation_aborted: a datagram that was already there completes
            // without an error after the socket was closed. Arming again would then
            // fail at once, over and over.
            if (ec == asio::error::operation_aborted || !socket.is_open()) {
                return;
            }
            if (!ec) {
                if (const auto header = streaming::decodeAudioPacketHeader(buffer.data(), n)) {
                    format = header->format;
                    loop.endPhase();
                    return;
                }
                const auto version = streaming::audioPacketVersion(buffer.data(), n);
                if (version && *version != streaming::kAudioPacketHeaderVersion && !reportedVersion) {
                    std::cerr << "A sender with protocol version " << +*version << " uses this group, but this receiver needs version "
                              << +streaming::kAudioPacketHeaderVersion << ": update the older one\n";
                    reportedVersion = true;
                }
            }
            receive();
        });
    };
    receive();

    asio::steady_timer timer{loop.io()};
    if (timeout) {
        timer.expires_after(*timeout);
        timer.async_wait([&loop](const asio::error_code& ec) {
            if (!ec) {
                loop.endPhase();
            }
        });
    }
    loop.run();
    timer.cancel();

    asio::error_code ignored;
    socket.close(ignored);
    loop.drain();       // the cancelled receive still refers to this function's locals
    return format;
}
