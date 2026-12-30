#ifndef STREAM_SOURCE_H
#define STREAM_SOURCE_H

#include <string>

#include <asio/ip/udp.hpp>

#include "netint.h"

// Where a stream is to be received: everything the receiver needs to know
// about a sender before the first packet.
struct StreamSource {
    net::Interface iface;
    asio::ip::udp::endpoint audio;      // the audio multicast group
    asio::ip::udp::endpoint clock;      // the clock-sync group
    std::string sender;                 // its name, if it was found by its announcement
};

#endif  // STREAM_SOURCE_H
