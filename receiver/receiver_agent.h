#ifndef RECEIVER_AGENT_H
#define RECEIVER_AGENT_H

#include <cstdint>
#include <optional>
#include <string>

#include "control_channel.h"
#include "control_loop.h"
#include "gain.h"
#include "stream_source.h"

// The receiver's side of the control channel: announces it, sets its volume
// when told to, and finds senders. Lives on the control thread, for as long as
// the program runs.
class ReceiverAgent {
public:
    struct Config {
        std::string name;
        std::string interfaceName;          // empty: all interfaces
        std::uint32_t outputLatencyUs = 0;
    };

    ReceiverAgent(ControlLoop& loop, const Config& config, Gain& gain);

    ReceiverAgent(const ReceiverAgent&) = delete;
    ReceiverAgent& operator=(const ReceiverAgent&) = delete;

    void start();

    // Runs the control loop until a sender announces itself: the one with this
    // name, or any if it is empty. Nothing if the program is to shut down.
    [[nodiscard]] std::optional<StreamSource> waitForSender(const std::string& wanted);

    void setPlaying(const std::string& sender);
    void setWaiting();

private:
    void onMessage(const control::Message& message, const net::Interface& from);
    [[nodiscard]] control::ReceiverAnnounce announcement() const;

    ControlLoop& loop_;
    const Config config_;
    Gain& gain_;

    control::ReceiverState state_ = control::ReceiverState::Waiting;
    std::string playing_;                   // the sender's name

    bool searching_ = false;
    std::string wanted_;
    std::optional<StreamSource> found_;

    control::ControlChannel channel_;       // after what its handler touches
    control::Beacon beacon_;
};

#endif  // RECEIVER_AGENT_H
