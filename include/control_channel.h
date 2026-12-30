#ifndef CONTROL_CHANNEL_H
#define CONTROL_CHANNEL_H

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>
#include <asio/steady_timer.hpp>

#include "control_message.h"
#include "netint.h"

namespace control {

// Sends and receives control messages on the network interfaces of this host.
//
// It has a socket per interface, so a message tells which interface leads to
// its sender: that is how a receiver finds its way on a host with several.
// Interfaces come and go, above all while a machine boots, so it looks for
// new ones every few seconds.
//
// Everything happens on the thread that runs `io`. Once stopped, or destroyed,
// its handler is not called any more.
class ControlChannel {
public:
    using Handler = std::function<void(const Message& message, const net::Interface& from)>;

    static constexpr auto kRefreshInterval = std::chrono::seconds(5);

    // Uses only the interface with this name, or all if it is empty.
    ControlChannel(asio::io_context& io, std::string interfaceName, Handler handler);
    ~ControlChannel();

    ControlChannel(const ControlChannel&) = delete;
    ControlChannel& operator=(const ControlChannel&) = delete;

    void start();
    void stop();

    // To every interface. Failures are not reported: announcements repeat.
    void send(const Message& message);

private:
    struct Link;
    struct State;
    static void refresh(const std::shared_ptr<State>& state);
    static void receive(const std::shared_ptr<State>& state, const std::shared_ptr<Link>& link);

    // Shared with the pending operations, which may outlive this object.
    std::shared_ptr<State> state_;
};

// Announces something once per second.
class Beacon {
public:
    using Source = std::function<Message()>;

    static constexpr auto kInterval = std::chrono::seconds(1);

    Beacon(asio::io_context& io, ControlChannel& channel, Source source);
    ~Beacon();

    Beacon(const Beacon&) = delete;
    Beacon& operator=(const Beacon&) = delete;

    void start();
    void stop();

    // Right now, on top of the regular ones: something has changed.
    void announce();

private:
    struct State;
    static void schedule(const std::shared_ptr<State>& state);

    std::shared_ptr<State> state_;
};

// This host's name without its domain, as a default name to announce.
[[nodiscard]] std::string defaultName();

}  // namespace control

#endif  // CONTROL_CHANNEL_H
