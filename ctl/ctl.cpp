// Lists the senders and receivers on the network and sets receivers' volumes.

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include <CLI/CLI.hpp>

#include "control_client.h"
#include "exit_codes.h"

namespace {

using control::ControlClient;
using control::Level;
using control::ReceiverState;

// Column widths by bytes, so non-ASCII names may sit a little off.
constexpr int kNameWidth = 20;

void printList(const ControlClient& client) {
    std::cout << std::left << std::fixed << std::setprecision(1);
    std::cout << "senders:\n";
    for (const auto& [name, sender] : client.senders()) {
        std::cout << "  " << std::setw(kNameWidth) << name << "  " << +sender.channels << " ch @ " << sender.sampleRate
                  << " Hz, latency " << sender.latencyUs / 1000.0 << " ms, audio " << sender.audio << ", clock " << sender.clock;
        if (const auto* iface = client.interfaceOf(name)) {
            std::cout << ", via " << iface->name;
        }
        std::cout << "\n";
    }
    if (client.senders().empty()) {
        std::cout << "  none\n";
    }

    std::cout << "receivers:\n";
    for (const auto& [name, receiver] : client.receivers()) {
        std::cout << "  " << std::setw(kNameWidth) << name << "  volume " << +receiver.volume << (receiver.muted ? " (muted)" : "")
                  << ", output latency " << receiver.outputLatencyUs / 1000.0 << " ms, ";
        if (receiver.state == ReceiverState::Playing) {
            std::cout << "playing" << (receiver.sender.empty() ? "" : " " + receiver.sender);
        } else {
            std::cout << "waiting for a stream";
        }
        std::cout << "\n";
    }
    if (client.receivers().empty()) {
        std::cout << "  none\n";
    }
}

// `target` is a receiver's name, or "all".
int setLevel(ControlClient& client, const std::string& target, const Level& level) {
    std::vector<std::string> targets{target};
    if (target == "all") {
        client.listen();
        targets.clear();
        for (const auto& [name, receiver] : client.receivers()) {
            targets.push_back(name);
        }
        if (targets.empty()) {
            std::cerr << "No receivers found\n";
            return exit_code::kNotFound;
        }
    }

    const std::vector<std::string> silent = client.setLevel(targets, level);
    for (const std::string& name : targets) {
        if (std::find(silent.begin(), silent.end(), name) != silent.end()) {
            std::cerr << name << " did not answer\n";
            continue;
        }
        const auto& receiver = client.receivers().at(name);
        std::cout << name << ": volume " << +receiver.volume << (receiver.muted ? " (muted)" : "") << "\n";
    }
    return silent.empty() ? 0 : exit_code::kNotFound;
}

}  // namespace

int main(int argc, char** argv) {
    CLI::App app{"Lists Vergil's senders and receivers and sets the receivers' volumes"};
    argv = app.ensure_utf8(argv);
    app.require_subcommand(1);

    std::string interfaceName;
    app.add_option("-n,--networkInterface", interfaceName, "Network interface; all of them if not given");

    auto* list = app.add_subcommand("list", "List the senders and receivers on the network");

    std::string target;
    std::uint8_t percent = 0;
    auto* volume = app.add_subcommand("volume", "Set a receiver's volume");
    volume->add_option("receiver", target, "The receiver's name, or all")->required();
    volume->add_option("percent", percent, "0 to 100")->required()->check(CLI::Range(0, 100));
    auto* mute = app.add_subcommand("mute", "Silence a receiver and keep its volume");
    mute->add_option("receiver", target, "The receiver's name, or all")->required();
    auto* unmute = app.add_subcommand("unmute", "Undo mute");
    unmute->add_option("receiver", target, "The receiver's name, or all")->required();

    CLI11_PARSE(app, argc, argv);

    try {
        if (!interfaceName.empty() && !net::find(interfaceName)) {
            std::cerr << "No such network interface: " << interfaceName << "\n";
            return exit_code::kNetwork;
        }
        ControlClient client{interfaceName};
        if (list->parsed()) {
            client.listen();
            printList(client);
            return 0;
        }
        return setLevel(client, target, {
            .volume = volume->parsed() ? std::optional{percent} : std::nullopt,
            .muted = volume->parsed() ? std::nullopt : std::optional{mute->parsed()},
        });
    } catch (const std::exception& e) {
        std::cerr << "Network error: " << e.what() << "\n";
        return exit_code::kNetwork;
    }
}
