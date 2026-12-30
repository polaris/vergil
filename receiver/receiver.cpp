#include <cstdint>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>

#include <asio.hpp>
#include <CLI/CLI.hpp>

// The audio headers below pull in the miniaudio declarations; the
// implementation block sits outside miniaudio.h's include guard, so it has to
// be compiled here, once.
#define MA_IMPLEMENTATION
#include <miniaudio.h>

#include "audio_context.h"
#include "control_loop.h"
#include "exit_codes.h"
#include "format_probe.h"
#include "netint.h"
#include "playback_session.h"
#include "playout_log.h"
#include "stream_defaults.h"
#include "stream_source.h"

using asio::ip::udp;

namespace {

struct Options {
    unsigned int outputDeviceIndex = 0;
    unsigned int periodSizeInFrames = streaming::kPeriodSizeInFrames;
    // From the start of a callback to its sound leaving the speaker. Differs per
    // device, driver and buffer setting, and miniaudio does not report it
    // reliably: measure it, and pass it per receiver.
    double outputLatencyMs = 0.0;
    std::string logPath;
    bool kernelTimestamps = false;
    std::string networkInterface;
    std::string multicastGroup{streaming::kDefaultAudioGroup};
    unsigned short multicastPort = streaming::kDefaultAudioPort;
};

void enumerateOutputDevices(const AudioContext& audio) {
    for (ma_uint32 deviceIndex = 0; deviceIndex < audio.playbackCount(); deviceIndex += 1) {
        const ma_device_info& info = audio.playbackInfo(deviceIndex);
        std::cout << deviceIndex << " - " << info.name
                  << (info.isDefault ? " (default)" : "") << "\n";
    }
}

// Returns an exit code if the program should end here (--help, enumeration,
// bad input), nothing if it should go on.
std::optional<int> parseOptions(int argc, char** argv, const AudioContext& audio, Options& opts) {
    CLI::App app{"Receiver"};
    argv = app.ensure_utf8(argv);

    app.add_flag("--enumOutputDevices",
        [&audio] (int64_t) {
            enumerateOutputDevices(audio);
            throw CLI::Success();
        }, "Enumerate audio output devices")
        ->trigger_on_parse();
    app.add_flag("--enumNetworkInterfaces",
        [] (int64_t) {
            net::printInterfaces(std::cout);
            throw CLI::Success();
        }, "Enumerate network interfaces")
        ->trigger_on_parse();

    app.add_option("-o,--outputDeviceIndex", opts.outputDeviceIndex, "Index of the audio output device")
        ->required();
    app.add_option("-f,--periodSizeInFrames", opts.periodSizeInFrames, "Period size in frames")
        ->check(CLI::PositiveNumber);
    app.add_option("--outputLatency", opts.outputLatencyMs,
                   "Milliseconds from the audio callback to the sound leaving the speaker; measure it per receiver")
        ->check(CLI::NonNegativeNumber);
    app.add_option("--log", opts.logPath,
                   "Write when each callback is heard and how far off it plays to this CSV file");
    app.add_flag("--kernelTimestamps", opts.kernelTimestamps,
                 "Clock sync: stamp received messages in the kernel, if the system offers it");
    app.add_option("-n,--networkInterface", opts.networkInterface, "Network interface");
    app.add_option("-m,--multicastGroup", opts.multicastGroup, "Multicast group address")
        ->check(CLI::ValidIPV4);
    app.add_option("-p,--multicastPort", opts.multicastPort, "Multicast port");

    // What CLI11_PARSE expands to; CLI::Success from the flags above lands here too.
    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& e) {
        return app.exit(e);
    }
    return std::nullopt;
}

// Where to listen. Throws StartupError if the interface cannot be told.
StreamSource resolveSource(const Options& opts) {
    const auto iface = !opts.networkInterface.empty() ? net::find(opts.networkInterface) : net::selectDefault();
    if (!iface) {
        throw StartupError{exit_code::kNetwork, !opts.networkInterface.empty()
            ? "No such network interface: " + opts.networkInterface
            : "No network interface, or more than one: name one with -n"};
    }
    std::cout << "Using network interface " << iface->name << " " << iface->address.to_string() << "\n";
    return {
        .iface = *iface,
        .audio = udp::endpoint(asio::ip::make_address(opts.multicastGroup), opts.multicastPort),
        .clock = udp::endpoint(asio::ip::make_address(streaming::kClockGroup), streaming::kClockPort),
    };
}

// Waits for a stream, plays it, and waits for the next, until a signal arrives.
void receive(ControlLoop& loop, AudioContext& audio, const Options& opts, std::ostream* log) {
    const ma_device_id& device = audio.playbackInfo(opts.outputDeviceIndex).id;

    while (!loop.shuttingDown()) {
        const StreamSource source = resolveSource(opts);
        std::cout << "Waiting for a stream on " << source.audio << "\n";
        const auto format = waitForFormat(loop, source);
        if (!format) {
            return;
        }

        const auto session = std::make_unique<PlaybackSession>(loop, audio, device, PlaybackSession::Config{
            .source = source,
            .format = *format,
            .periodSizeInFrames = opts.periodSizeInFrames,
            .outputLatencyMs = opts.outputLatencyMs,
            .kernelTimestamps = opts.kernelTimestamps,
            .log = log,
        });
        switch (session->run()) {
            case PlaybackSession::End::Shutdown:
                return;
            case PlaybackSession::End::FormatChanged:
                std::cout << "The sender changed the stream format\n";
                break;
            case PlaybackSession::End::StreamEnded:
                std::cout << "The stream has ended\n";
                break;
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    AudioContext audio;
    if (!audio.init()) {
        std::cerr << "Failed to initialise the audio context\n";
        return exit_code::kAudio;
    }
    if (audio.playbackCount() == 0) {
        std::cerr << "No audio playback devices available\n";
        return exit_code::kAudio;
    }

    Options opts;
    if (const auto exitCode = parseOptions(argc, argv, audio, opts)) {
        return *exitCode;
    }

    if (opts.outputDeviceIndex >= audio.playbackCount()) {
        std::cerr << "Output device with index " << opts.outputDeviceIndex << " not available\n";
        return exit_code::kAudio;
    }

    // Opened up front, so a bad path fails before anything starts.
    std::ofstream logFile;
    if (!opts.logPath.empty()) {
        logFile.open(opts.logPath);
        if (!logFile) {
            std::cerr << "Cannot write the log file " << opts.logPath << "\n";
            return exit_code::kFile;
        }
        PlayoutLogWriter::writeHeader(logFile);
    }

    try {
        ControlLoop loop;
        receive(loop, audio, opts, logFile.is_open() ? &logFile : nullptr);
    } catch (const StartupError& e) {
        std::cerr << e.what() << "\n";
        return e.exitCode();
    } catch (const std::exception& e) {
        std::cerr << "Network error: " << e.what() << "\n";
        return exit_code::kNetwork;
    }
    return 0;
}
