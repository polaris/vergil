#ifndef CONTROL_CLIENT_H
#define CONTROL_CLIENT_H

#include <chrono>
#include <map>
#include <string>
#include <vector>

#include <asio/io_context.hpp>

#include "control_channel.h"
#include "control_message.h"

namespace control {

// The control channel for command-line tools: every call blocks until it is
// done. Single-threaded.
class ControlClient {
public:
    // Announcements come once per second; this long hears each at least once.
    static constexpr auto kListenTime = std::chrono::milliseconds(1300);
    static constexpr auto kConfirmTime = std::chrono::milliseconds(2500);

    // Uses only the interface with this name, or all if it is empty.
    explicit ControlClient(const std::string& interfaceName);

    // Collects announcements for a while.
    void listen(std::chrono::milliseconds duration = kListenTime);

    [[nodiscard]] const std::map<std::string, SenderAnnounce>& senders() const noexcept { return senders_; }
    [[nodiscard]] const std::map<std::string, ReceiverAnnounce>& receivers() const noexcept { return receivers_; }

    // The interface each sender was heard on.
    [[nodiscard]] const net::Interface* interfaceOf(const std::string& sender) const;

    // Changes the level of each target and waits until all of them announce
    // it. Returns those that did not.
    [[nodiscard]] std::vector<std::string> setLevel(std::vector<std::string> targets, const Level& level,
                                                    std::chrono::milliseconds timeout = kConfirmTime);

private:
    void onMessage(const Message& message, const net::Interface& from);

    asio::io_context io_;
    std::map<std::string, SenderAnnounce> senders_;
    std::map<std::string, net::Interface> interfaces_;
    std::map<std::string, ReceiverAnnounce> receivers_;
    ControlChannel channel_;        // after what its handler touches
};

// Whether an announcement shows the level that was asked for.
[[nodiscard]] bool hasLevel(const ReceiverAnnounce& receiver, const Level& level) noexcept;

}  // namespace control

#endif  // CONTROL_CLIENT_H
