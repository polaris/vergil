// Measures with a microphone how late the receivers' sound really is, one
// after the other. Suggests each one's --outputLatency, and shows how far
// apart they are.
//
// The sender plays its test signal, a noise burst every second. Its packets
// say when each burst is due at the speakers; the recording shows when it
// arrived. This program follows the sender's clock like a receiver does, so
// it can run on any host, with its microphone in front of the speaker.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include <asio.hpp>
#include <CLI/CLI.hpp>

#define MA_IMPLEMENTATION
#include <miniaudio.h>

#include "audio_context.h"
#include "audio_packet.h"
#include "audio_recorder.h"
#include "clock_helper.h"
#include "clock_sync.h"
#include "control_client.h"
#include "control_loop.h"
#include "exit_codes.h"
#include "latency_analysis.h"
#include "netint.h"
#include "stream_defaults.h"

namespace {

// Where to look for a burst around the time it is due. A receiver whose
// output latency is not set yet is late by all of it.
constexpr double kEarliest = -0.100;    // seconds
constexpr double kLatest = 0.500;

constexpr double kSpeedOfSound = 343.0;     // m/s
constexpr double kShaky = 0.0005;           // seconds of typical deviation; a calm system stays well below
constexpr auto kLockTimeout = std::chrono::seconds(20);

struct Options {
    bool enumDevices = false;
    std::optional<ma_uint32> deviceIndex;
    std::string deviceName;
    std::string receiver;
    std::string sender;
    std::string networkInterface;
    int bursts = 10;
    double inputLatencyMs = 0.0;
    double distance = 0.0;
    bool verbose = false;
};

std::optional<int> parseOptions(int argc, char** argv, Options& opts) {
    CLI::App app{"Measures a receiver's output latency with a microphone. The sender has to run with --testSignal"};
    argv = app.ensure_utf8(argv);
    app.add_flag("--enumInputDevices", opts.enumDevices, "List the audio input devices and exit");
    auto* index = app.add_option("-i,--inputDeviceIndex", opts.deviceIndex, "Index of the microphone");
    app.add_option("--inputDevice", opts.deviceName,
                   "Name of the microphone, or an unambiguous part of it; the default device if neither is given")
        ->excludes(index);
    app.add_option("-r,--receiver", opts.receiver,
                   "Name of the receiver to measure; all of them, one after the other, if not given. The others are muted meanwhile");
    app.add_option("--sender", opts.sender, "Name of the sender; needed if there are several");
    app.add_option("-n,--networkInterface", opts.networkInterface, "Network interface; all of them if not given");
    app.add_option("--bursts", opts.bursts, "Bursts to measure, one per second")
        ->check(CLI::Range(3, 120));
    app.add_option("--inputLatency", opts.inputLatencyMs,
                   "Milliseconds from sound reaching the microphone to the audio callback, if known")
        ->check(CLI::NonNegativeNumber);
    app.add_option("--distance", opts.distance, "Metres between the speaker and the microphone")
        ->check(CLI::Range(0.0, 50.0));
    app.add_flag("-v,--verbose", opts.verbose, "Print every burst");
    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& e) {
        return app.exit(e);
    }
    return std::nullopt;
}

class Failure : public std::runtime_error {
public:
    Failure(int code, const std::string& what)
    : std::runtime_error{what}
    , exitCode{code} {
    }
    const int exitCode;
};

// The one entry of `found` with this name, or the only one if it is empty.
template <typename T>
const T& choose(const std::map<std::string, T>& found, const std::string& name, const std::string& what, const std::string& option) {
    if (found.empty()) {
        throw Failure{exit_code::kNotFound, "No " + what + " found on the network"};
    }
    if (name.empty() && found.size() == 1) {
        return found.begin()->second;
    }
    if (const auto entry = found.find(name); entry != found.end()) {
        return entry->second;
    }
    std::string names;
    for (const auto& [other, value] : found) {
        names += (names.empty() ? "" : ", ") + other;
    }
    throw Failure{exit_code::kNotFound, (name.empty() ? "There are several " + what + "s, choose one with " + option + ": "
                                                      : "No " + what + " called " + name + ", but: ") + names};
}

// Mutes every other receiver, and brings them back.
class OnlyThisOne {
public:
    OnlyThisOne(control::ControlClient& client, const std::string& keep)
    : client_{client} {
        for (const auto& [name, receiver] : client.receivers()) {
            if (name != keep && !receiver.muted) {
                muted_.push_back(name);
            }
        }
        for (const std::string& name : client_.setLevel(muted_, {.muted = true})) {
            std::cerr << "Could not mute " << name << "; it may disturb the measurement\n";
        }
    }

    ~OnlyThisOne() {
        try {
            for (const std::string& name : client_.setLevel(muted_, {.muted = false})) {
                std::cerr << "Could not unmute " << name << ": run vergil-ctl unmute " << name << "\n";
            }
        } catch (const std::exception& e) {
            std::cerr << "Could not unmute the other receivers: " << e.what() << "\n";
        }
    }

    OnlyThisOne(const OnlyThisOne&) = delete;
    OnlyThisOne& operator=(const OnlyThisOne&) = delete;

private:
    control::ControlClient& client_;
    std::vector<std::string> muted_;
};

// Records into memory set aside beforehand, so the audio thread does not
// allocate. Read the result only once the device has stopped.
class Recorder {
public:
    Recorder(AudioContext& audio, const ma_device_id& device, double seconds) {
        const AudioRecorder::Config config{
            .format = ma_format_s16,
            .channels = 0,
            .sampleRate = 0,
            .periodSizeInFrames = streaming::kPeriodSizeInFrames,
            .periods = streaming::kNumPeriods,
        };
        if (!device_.open(audio, device, config, &Recorder::onCapture, this)) {
            throw Failure{exit_code::kAudio, "Failed to open the microphone"};
        }
        recording_.sampleRate = device_.sampleRate();
        recording_.samples.resize(static_cast<std::size_t>(seconds * device_.sampleRate()));
        recording_.blocks.resize(recording_.samples.size() / 16);
    }

    void start() {
        if (!device_.start()) {
            throw Failure{exit_code::kAudio, "Failed to start the microphone"};
        }
    }

    [[nodiscard]] Recording finish() {
        device_.stop();
        recording_.samples.resize(sampleCount_);
        recording_.blocks.resize(blockCount_);
        return std::move(recording_);
    }

    [[nodiscard]] unsigned int sampleRate() const { return device_.sampleRate(); }

private:
    static void onCapture(void* user, const void* input, ma_uint32 frameCount) {
        const double now = toSeconds(sinceEpoch(std::chrono::steady_clock::now()));
        auto& self = *static_cast<Recorder*>(user);
        Recording& to = self.recording_;
        if (self.sampleCount_ + frameCount > to.samples.size() || self.blockCount_ == to.blocks.size()) {
            return;     // full
        }
        const auto* frame = static_cast<const std::int16_t*>(input);
        const ma_uint32 channels = self.device_.channels();
        for (ma_uint32 i = 0; i < frameCount; ++i, frame += channels) {
            float sum = 0.0f;
            for (ma_uint32 c = 0; c < channels; ++c) {
                sum += static_cast<float>(frame[c]);
            }
            to.samples[self.sampleCount_++] = sum / (32768.0f * static_cast<float>(channels));
        }
        to.blocks[self.blockCount_++] = {.end = self.sampleCount_, .time = now};
    }

    Recording recording_;
    std::size_t sampleCount_ = 0;
    std::size_t blockCount_ = 0;
    AudioRecorder device_;      // after what its callback touches
};

// Notes when each burst in the stream is due, in master time.
class BurstWatcher {
public:
    BurstWatcher(asio::io_context& io, const asio::ip::udp::endpoint& group, const net::Interface& iface)
    : socket_{io} {
        net::configureReceiver(socket_, group, iface);
        receive();
    }

    [[nodiscard]] const std::vector<double>& due() const noexcept { return due_; }
    [[nodiscard]] unsigned int streamRate() const noexcept { return streamRate_; }
    [[nodiscard]] bool heardPackets() const noexcept { return streamRate_ != 0; }

    void stop() {
        asio::error_code ignored;
        socket_.close(ignored);
    }

private:
    void receive() {
        socket_.async_receive(asio::buffer(buffer_), [this](const asio::error_code& ec, std::size_t n) {
            // Not only operation_aborted: a datagram that was already there completes
            // without an error after the socket was closed. Arming again would then
            // fail at once, over and over.
            if (ec == asio::error::operation_aborted || !socket_.is_open()) {
                return;
            }
            if (!ec) {
                onPacket(std::span{buffer_}.first(n));
            }
            receive();
        });
    }

    void onPacket(std::span<const std::uint8_t> datagram) {
        const auto header = streaming::decodeAudioPacketHeader(datagram.data(), datagram.size());
        const std::size_t bytes = header ? header->frames * header->format.bytesPerFrame() : 0;
        if (!header || header->type != streaming::PacketType::Audio || datagram.size() != streaming::kAudioPacketHeaderBytes + bytes) {
            return;
        }
        if (header->format.sampleRate != streamRate_) {
            streamRate_ = header->format.sampleRate;
            burst_ = streamBurst(streamRate_);
        }
        samples_.resize(bytes / sizeof(std::int16_t));
        std::memcpy(samples_.data(), datagram.data() + streaming::kAudioPacketHeaderBytes, bytes);
        if (const auto start = findBurstStart(samples_, header->format.channels, burst_)) {
            due_.push_back(static_cast<double>(header->t) * 1e-9 + static_cast<double>(*start) / streamRate_);
        }
    }

    asio::ip::udp::socket socket_;
    std::array<std::uint8_t, 8192> buffer_{};
    std::vector<std::int16_t> samples_;
    std::vector<std::int16_t> burst_;
    std::vector<double> due_;
    unsigned int streamRate_ = 0;
};

// Runs the control loop until `done`, checking a few times per second.
// Returns false at the deadline. Throws if the user interrupts.
bool waitUntil(ControlLoop& loop, std::chrono::steady_clock::duration timeout, const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        asio::steady_timer timer{loop.io(), std::chrono::milliseconds(100)};
        timer.async_wait([&loop](const asio::error_code& ec) {
            if (!ec) {
                loop.endPhase();
            }
        });
        if (!loop.run()) {
            throw Failure{exit_code::kInterrupted, "Interrupted"};
        }
    }
    return true;
}

struct Result {
    std::string receiver;
    double late = 0.0;          // seconds between due and heard, the microphone's latency included
    double spread = 0.0;        // typical deviation of a single burst from that
    double suggested = 0.0;     // --outputLatency, seconds
};

// What all measurements of a run share.
struct Setup {
    const Options& opts;
    AudioContext& audio;
    const ma_device_id& microphone;
    ControlLoop& loop;
    control::ControlClient& client;
    const clocksync::ClockSync& clock;
    BurstWatcher& watcher;
};

Result measure(Setup& setup, const control::ReceiverAnnounce& receiver) {
    const Options& opts = setup.opts;
    if (receiver.muted || receiver.volume == 0) {
        throw Failure{exit_code::kNotFound, receiver.name + " is muted"};
    }
    if (receiver.state != control::ReceiverState::Playing) {
        throw Failure{exit_code::kNotFound, receiver.name + " is not playing"};
    }

    const OnlyThisOne quiet{setup.client, receiver.name};
    Recorder recorder{setup.audio, setup.microphone, opts.bursts + 5.0};

    std::cout << receiver.name << ": listening to " << opts.bursts << " bursts" << std::endl;
    const std::size_t before = setup.watcher.due().size();
    recorder.start();
    (void)waitUntil(setup.loop, std::chrono::seconds(opts.bursts + 3), [&] {
        return setup.watcher.due().size() >= before + static_cast<std::size_t>(opts.bursts);
    });
    // The last one still has to be heard: its packet came a latency ahead.
    (void)waitUntil(setup.loop, std::chrono::milliseconds(1000), [] { return false; });
    const Recording recording = recorder.finish();

    const auto mapping = setup.clock.mapping();
    const auto sampleClock = fitSampleClock(recording);
    if (!mapping || !sampleClock) {
        throw Failure{exit_code::kAudio, "The microphone delivered nothing"};
    }

    const BurstTemplate burst = burstTemplate(setup.watcher.streamRate(), recorder.sampleRate());
    std::vector<double> late;       // seconds
    for (std::size_t i = before; i < setup.watcher.due().size(); ++i) {
        const double dueLocal = masterToLocal(setup.watcher.due()[i], *mapping);
        const auto match = findBurst(recording.samples, sampleClock->positionOf(dueLocal + kEarliest),
                                     sampleClock->positionOf(dueLocal + kLatest), burst);
        if (match) {
            late.push_back(sampleClock->timeOf(match->position) - dueLocal);
        }
        if (opts.verbose) {
            std::cout << "  burst " << i - before + 1 << ": ";
            if (match) {
                std::cout << late.back() * 1e3 << " ms after it was due, clarity " << match->clarity << "\n";
            } else {
                std::cout << "not heard\n";
            }
        }
    }
    if (late.size() < 3) {
        float peak = 0.0f;
        for (const float sample : recording.samples) {
            peak = std::max(peak, std::abs(sample));
        }
        const std::string heard = "Heard only " + std::to_string(late.size()) + " of " + std::to_string(opts.bursts)
            + " bursts from " + receiver.name;
        throw Failure{exit_code::kAudio, peak == 0.0f
            ? heard + ": the microphone records nothing but silence. Check the device, and that this program may use it"
            : heard + ": move the microphone closer or turn up the volume"};
    }

    Result result{.receiver = receiver.name, .late = median(late)};
    for (double& value : late) {
        value = std::abs(value - result.late);
    }
    result.spread = median(late);
    result.suggested = receiver.outputLatencyUs * 1e-6 + result.late - opts.inputLatencyMs * 1e-3 - opts.distance / kSpeedOfSound;

    std::cout << "  heard " << late.size() << " bursts, " << result.late * 1e3 << " ms after they were due (typical deviation "
              << result.spread * 1e3 << " ms)\n"
              << "  its setting now: outputLatency = " << receiver.outputLatencyUs * 1e-3 << "\n"
              << "  suggested:       outputLatency = " << std::max(result.suggested, 0.0) * 1e3 << "\n";
    if (result.spread > kShaky) {
        std::cout << "  The bursts did not come evenly: its audio device or a host is too busy. Better measure again.\n";
    }
    if (result.suggested < 0.0) {
        std::cout << "  It plays too early even without any. Check --inputLatency and --distance.\n";
    }
    std::cout << std::flush;
    return result;
}

// How far apart the speakers are, as they are set now.
void printComparison(const std::vector<Result>& results) {
    const auto [first, last] = std::minmax_element(results.begin(), results.end(),
        [](const Result& a, const Result& b) { return a.late < b.late; });
    std::cout << "\nWith the settings of now, " << first->receiver << " is heard first:\n";
    for (const Result& result : results) {
        std::cout << "  " << std::left << std::setw(20) << result.receiver << "  +" << (result.late - first->late) * 1e3 << " ms\n";
    }
    std::cout << "The speakers are up to " << (last->late - first->late) * 1e3 << " ms apart.\n";
}

int run(const Options& opts, AudioContext& audio, const ma_device_id& microphone) {
    ControlLoop loop;       // first: from here on Ctrl+C lets the cleanup run
    control::ControlClient client{opts.networkInterface};
    client.listen();
    const control::SenderAnnounce sender = choose(client.senders(), opts.sender, "sender", "--sender");
    const net::Interface iface = *client.interfaceOf(sender.name);
    std::vector<control::ReceiverAnnounce> receivers;
    if (!opts.receiver.empty()) {
        receivers.push_back(choose(client.receivers(), opts.receiver, "receiver", "--receiver"));
    } else {
        for (const auto& [name, receiver] : client.receivers()) {
            if (receiver.sender == sender.name || receiver.sender.empty()) {
                receivers.push_back(receiver);
            }
        }
    }
    if (receivers.empty()) {
        throw Failure{exit_code::kNotFound, "No receiver plays " + sender.name};
    }

    clocksync::ClockSync clock{clocksync::Config{
        .group = sender.clock,
        .iface = iface,
        .nodeId = clocksync::randomNodeId(),
    }, clocksync::Role::Slave};
    BurstWatcher watcher{loop.io(), sender.audio, iface};

    std::cout << "Synchronizing with the clock of " << sender.name << std::endl;
    clock.start();
    if (!waitUntil(loop, kLockTimeout, [&clock] { return clock.state().value == State::Locked; })) {
        throw Failure{exit_code::kNetwork, "The clock did not lock"};
    }
    if (!watcher.heardPackets()) {
        throw Failure{exit_code::kNetwork, "No packets arrive from " + sender.name};
    }
    if (watcher.due().empty()) {
        throw Failure{exit_code::kNotFound, sender.name + " does not send the test signal: start it with --testSignal"};
    }

    std::cout << std::fixed << std::setprecision(2);
    Setup setup{opts, audio, microphone, loop, client, clock, watcher};
    std::vector<Result> results;
    int exitCode = 0;
    for (const control::ReceiverAnnounce& receiver : receivers) {
        try {
            results.push_back(measure(setup, receiver));
        } catch (const Failure& e) {
            if (e.exitCode == exit_code::kInterrupted || receivers.size() == 1) {
                throw;
            }
            std::cerr << e.what() << "\n";      // the others can still be measured
            exitCode = e.exitCode;
        }
    }
    watcher.stop();
    loop.drain();

    if (results.size() > 1) {
        printComparison(results);
    }
    if (opts.inputLatencyMs == 0.0 && !results.empty()) {
        std::cout << "\nAll values include the latency of this microphone. That does no harm as long as all\n"
                     "receivers are measured with the same one, at the same distance from their speakers.\n";
    }
    return exitCode;
}

}  // namespace

int main(int argc, char** argv) {
    Options opts;
    if (const auto exitCode = parseOptions(argc, argv, opts)) {
        return *exitCode;
    }
    AudioContext audio;
    if (!audio.init()) {
        std::cerr << "Failed to initialise the audio context\n";
        return exit_code::kAudio;
    }
    if (opts.enumDevices) {
        audio.printCapture(std::cout);
        return 0;
    }
    const auto device = audio.selectCapture(opts.deviceIndex, opts.deviceName, std::cerr);
    if (!device) {
        return exit_code::kAudio;
    }
    std::cout << "Using microphone " << audio.captureInfo(*device).name << "\n";

    try {
        return run(opts, audio, audio.captureInfo(*device).id);
    } catch (const Failure& e) {
        std::cerr << e.what() << "\n";
        return e.exitCode;
    } catch (const std::exception& e) {
        std::cerr << "Network error: " << e.what() << "\n";
        return exit_code::kNetwork;
    }
}
