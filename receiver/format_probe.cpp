#include "format_probe.h"

#include <array>
#include <cstdint>
#include <functional>
#include <iostream>

#include <asio/buffer.hpp>

std::optional<streaming::StreamFormat> waitForFormat(ControlLoop& loop, const StreamSource& source) {
    asio::ip::udp::socket socket{loop.io()};
    net::configureReceiver(socket, source.audio, source.iface);

    std::optional<streaming::StreamFormat> format;
    std::array<std::uint8_t, 8192> buffer;
    bool reportedVersion = false;

    std::function<void()> receive = [&] {
        socket.async_receive(asio::buffer(buffer), [&](const asio::error_code& ec, std::size_t n) {
            if (ec == asio::error::operation_aborted) {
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
    loop.run();

    asio::error_code ignored;
    socket.close(ignored);
    loop.drain();       // the cancelled receive still refers to this function's locals
    return format;
}
