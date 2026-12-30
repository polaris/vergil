#include "receiver_agent.h"

#include <iostream>
#include <utility>

ReceiverAgent::ReceiverAgent(ControlLoop& loop, const Config& config, Gain& gain)
: loop_{loop}
, config_{config}
, gain_{gain}
, channel_{loop.io(), config.interfaceName,
           [this](const control::Message& message, const net::Interface& from) { onMessage(message, from); }}
, beacon_{loop.io(), channel_, [this] { return control::Message{announcement()}; }} {
}

void ReceiverAgent::start() {
    channel_.start();
    beacon_.start();
}

std::optional<StreamSource> ReceiverAgent::waitForSender(const std::string& wanted) {
    wanted_ = wanted;
    found_.reset();
    searching_ = true;
    loop_.run();
    searching_ = false;
    return loop_.shuttingDown() ? std::nullopt : std::exchange(found_, std::nullopt);
}

void ReceiverAgent::setPlaying(const std::string& sender) {
    state_ = control::ReceiverState::Playing;
    playing_ = sender;
    beacon_.announce();
}

void ReceiverAgent::setWaiting() {
    state_ = control::ReceiverState::Waiting;
    playing_.clear();
    beacon_.announce();
}

void ReceiverAgent::onMessage(const control::Message& message, const net::Interface& from) {
    if (const auto* sender = std::get_if<control::SenderAnnounce>(&message)) {
        if (searching_ && !found_ && (wanted_.empty() || sender->name == wanted_)) {
            found_ = StreamSource{
                .iface = from,
                .audio = sender->audio,
                .clock = sender->clock,
                .sender = sender->name,
            };
            loop_.endPhase();
        }
        return;
    }
    const auto* set = std::get_if<control::SetLevel>(&message);
    if (set == nullptr || set->target != config_.name) {
        return;
    }
    if (set->level.volume) {
        gain_.setVolume(*set->level.volume);
    }
    if (set->level.muted) {
        gain_.setMuted(*set->level.muted);
    }
    beacon_.announce();     // also when nothing changed: the first answer may have got lost
}

control::ReceiverAnnounce ReceiverAgent::announcement() const {
    return {
        .state = state_,
        .volume = static_cast<std::uint8_t>(gain_.volume()),
        .muted = gain_.muted(),
        .outputLatencyUs = config_.outputLatencyUs,
        .name = config_.name,
        .sender = playing_,
    };
}
