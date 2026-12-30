#ifndef CONTROL_LOOP_H
#define CONTROL_LOOP_H

#include <csignal>

#include <asio/io_context.hpp>
#include <asio/signal_set.hpp>

// The event loop of a program that goes through phases, such as waiting for a
// stream and then playing it. Runs on the main thread. Packets and audio have
// threads of their own and never wait for it.
class ControlLoop {
public:
    ControlLoop()
    : signals_{io_, SIGINT, SIGTERM} {
        signals_.async_wait([this](const asio::error_code& ec, int) {
            if (!ec) {
                shuttingDown_ = true;
                io_.stop();
            }
        });
    }

    ControlLoop(const ControlLoop&) = delete;
    ControlLoop& operator=(const ControlLoop&) = delete;

    [[nodiscard]] asio::io_context& io() noexcept { return io_; }
    [[nodiscard]] bool shuttingDown() const noexcept { return shuttingDown_; }

    // Runs until a handler calls endPhase() or a SIGINT or SIGTERM arrives.
    // Returns false in the latter case.
    bool run() {
        if (!shuttingDown_) {
            io_.restart();
            io_.run();
        }
        return !shuttingDown_;
    }

    void endPhase() { io_.stop(); }

    // Runs what is ready, without waiting. Call it after cancelling a phase's
    // operations and before destroying what their handlers refer to: a
    // cancelled operation still completes, with operation_aborted.
    void drain() {
        io_.restart();
        io_.poll();
    }

private:
    asio::io_context io_;
    asio::signal_set signals_;
    bool shuttingDown_ = false;
};

#endif  // CONTROL_LOOP_H
