#include "control_client.h"

#include <algorithm>
#include <utility>

namespace control {

ControlClient::ControlClient(const std::string& interfaceName)
: channel_{io_, interfaceName, [this](const Message& message, const net::Interface& from) { onMessage(message, from); }} {
    channel_.start();
}

void ControlClient::listen(std::chrono::milliseconds duration) {
    io_.restart();
    io_.run_for(duration);
}

const net::Interface* ControlClient::interfaceOf(const std::string& sender) const {
    const auto found = interfaces_.find(sender);
    return found != interfaces_.end() ? &found->second : nullptr;
}

std::vector<std::string> ControlClient::setLevel(std::vector<std::string> targets, const Level& level,
                                                 std::chrono::milliseconds timeout) {
    constexpr auto kResend = std::chrono::milliseconds(200);

    // Only announcements from here on count: an old one may show the same
    // level although the receiver is gone.
    for (const std::string& target : targets) {
        receivers_.erase(target);
    }
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!targets.empty() && std::chrono::steady_clock::now() < deadline) {
        for (const std::string& target : targets) {
            channel_.send(SetLevel{.level = level, .target = target});
        }
        listen(kResend);
        std::erase_if(targets, [this, &level](const std::string& target) {
            const auto found = receivers_.find(target);
            return found != receivers_.end() && hasLevel(found->second, level);
        });
    }
    return targets;
}

void ControlClient::onMessage(const Message& message, const net::Interface& from) {
    if (const auto* sender = std::get_if<SenderAnnounce>(&message)) {
        senders_[sender->name] = *sender;
        interfaces_[sender->name] = from;
    } else if (const auto* receiver = std::get_if<ReceiverAnnounce>(&message)) {
        receivers_[receiver->name] = *receiver;
    }
}

bool hasLevel(const ReceiverAnnounce& receiver, const Level& level) noexcept {
    return (!level.volume || receiver.volume == *level.volume)
        && (!level.muted || receiver.muted == *level.muted);
}

}  // namespace control
