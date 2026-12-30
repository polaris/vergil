#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <future>
#include <iostream>
#include <optional>
#include <random>
#include <semaphore>
#include <set>
#include <span>
#include <string>
#include <thread>

#include <asio.hpp>
#include <CLI/CLI.hpp>

// The audio headers below pull in the miniaudio declarations; the
// implementation block sits outside miniaudio.h's include guard, so it has to
// be compiled here, once.
#define MA_IMPLEMENTATION
#include <miniaudio.h>

#include "audio_context.h"
#include "audio_packet.h"
#include "audio_recorder.h"
#include "clock_sync.h"
#include "control_channel.h"
#include "exit_codes.h"
#include "fec.h"
#include "netint.h"
#include "packet_ring.h"
#include "send_stats.h"
#include "shutdown_signal.h"
#include "stream_defaults.h"
#include "stream_ring.h"
#include "test_signal.h"
#include "thread_priority.h"
#include "time_filter.h"

using asio::ip::udp;
using Clock = std::chrono::steady_clock;

using streaming::kAudioPacketHeaderBytes;
using streaming::kBandwidth;
using streaming::kNumPeriods;
using streaming::kPeriodSizeInFrames;
using streaming::kStartBandwidth;
using streaming::kStartSeconds;

namespace {

// CPU the send thread needs per packet, at most; for the real-time scheduler.
constexpr auto kSendComputation = std::chrono::microseconds(500);

// From capture to the receivers' speakers. It has to cover the worst network
// delay plus each receiver's output latency; what is left, receivers spend
// waiting in their ring.
constexpr double kDefaultLatencyMs = 100.0;

// A quarter more traffic, and bursts of two lost packets are repaired.
constexpr streaming::FecConfig kDefaultFec{.group = 4, .stride = 2};

// Audio thread -> send thread: one encoded packet per capture callback.
using PacketsReady = std::counting_semaphore<>;

struct CaptureState {
    streaming::StreamFormat format;
    double latency = 0.0;               // L, seconds from capture to the receivers' speakers
    bool testSignal = false;            // send TestSignal in place of the input

    PacketRing* ring = nullptr;
    PacketsReady* ready = nullptr;
    CaptureStats* stats = nullptr;

    Clock::time_point origin;
    std::uint64_t originNs = 0;         // origin in master time: ns since the steady clock's epoch

    // Audio thread only.
    std::uint32_t session = 0;          // new for every run, so receivers can tell a restart from loss
    std::uint32_t sequence = 0;
    TimeFilter timeFilter{};
    TestSignal signal{};
};

void printSendStats(const SendStats& stats, const CaptureStats& capture) {
    std::cerr << "packets " << stats.packets
              << ", parity packets " << stats.parityPackets
              << ", dropped packets " << capture.droppedPackets.load()
              << ", oversize packets " << capture.oversizePackets.load()
              << ", send errors " << stats.sendErrors
              << ", ring high water " << stats.ringHighWater
              << "\n";
    if (stats.lastSendError) {
        std::cerr << "last send error: " << stats.lastSendError.message() << "\n";
    }
}

// Smoothed start time of this callback, in seconds since origin. The raw
// callback times are bursty; every receiver steers toward the stamps, so they
// have to lie on a smooth line, with as little callback jitter as possible.
[[nodiscard]] double trackCaptureClock(CaptureState& s, ma_uint32 frameCount) {
    const double t = std::chrono::duration<double>(Clock::now() - s.origin).count();

    // Also true on the first call. The filter assumes a fixed callback size,
    // so a change starts it over, and a new session with it: receivers then
    // re-align to the new timeline instead of following a jump in it.
    if (frameCount != s.timeFilter.framesPerPeriod()) {
        if (s.timeFilter.framesPerPeriod() != 0) {
            ++s.session;
        }
        s.timeFilter.configure(kBandwidth, frameCount, s.format.sampleRate, kStartBandwidth, kStartSeconds);
        s.timeFilter.reset(t);
        return s.timeFilter.time();
    }

    s.timeFilter.update(t);
    if (s.timeFilter.lost()) {
        // The input lost audio, so what follows belongs to another timeline.
        ++s.session;
        s.timeFilter.reset(t);
    }
    return s.timeFilter.time();
}

// Every callback stamps its frames with the time they are to be heard and
// hands them to the send thread as one packet.
void onCapture(void* user, const void* input, ma_uint32 frameCount) {
    auto& s = *static_cast<CaptureState*>(user);

    // First, so the timeline runs on through dropped packets.
    const double captured = trackCaptureClock(s, frameCount);

    const std::size_t payload = frameCount * s.format.bytesPerFrame();
    if (payload > streaming::kMaxAudioPayload) {
        s.stats->oversizePackets.fetch_add(1, std::memory_order_relaxed);
        return;
    }

    Slot* slot = s.ring->claim();
    if (!slot) {
        s.stats->droppedPackets.fetch_add(1, std::memory_order_relaxed);
        ++s.sequence;
        return;
    }

    const streaming::AudioPacketHeader header{
        .format  = s.format,
        .session = s.session,
        .seq     = s.sequence++,
        .frames  = frameCount,
        .t       = s.originNs + static_cast<std::uint64_t>(std::llround((captured + s.latency) * 1e9)),
    };
    std::uint8_t encoded[kAudioPacketHeaderBytes];
    streaming::encodeAudioPacketHeader(header, encoded);

    std::memcpy(slot->data.data(), encoded, kAudioPacketHeaderBytes);
    std::uint8_t* pcm = slot->data.data() + kAudioPacketHeaderBytes;
    if (s.testSignal) {
        // The slot is a byte array: build the samples aside, then copy.
        std::int16_t samples[streaming::kMaxAudioPayload / sizeof(std::int16_t)];
        s.signal.fill(samples, frameCount);
        std::memcpy(pcm, samples, payload);
    } else {
        std::memcpy(pcm, input, payload);
    }
    slot->length = static_cast<std::uint32_t>(kAudioPacketHeaderBytes + payload);

    s.ring->commit();
    s.ready->release();
}

// Sends what the capture callback queues, on a thread of its own: a blocking
// send per packet, woken once per packet.
class PacketSender {
public:
    PacketSender(udp::socket& tx, PacketRing& ring, PacketsReady& ready, const streaming::FecConfig& fec,
                 SendStats& stats)
    : tx_{tx}
    , ring_{ring}
    , ready_{ready}
    , stats_{stats}
    , fec_{fec} {
    }

    PacketSender(const PacketSender&) = delete;
    PacketSender& operator=(const PacketSender&) = delete;

    // The send thread's body; returns once stop() is called.
    void run() {
        while (running_.load(std::memory_order_relaxed)) {
            ready_.acquire();
            stats_.ringHighWater = std::max(stats_.ringHighWater, ring_.size());
            while (const Slot* slot = ring_.front()) {
                const auto datagram = std::span{slot->data}.first(slot->length);
                send(datagram);
                ++stats_.packets;
                if (const auto parity = fec_.add(datagram); !parity.empty()) {
                    send(parity);
                    ++stats_.parityPackets;
                }
                ring_.pop();
            }
        }
    }

    // From any thread. Packets queued after the last wake-up are not sent.
    void stop() {
        running_.store(false, std::memory_order_relaxed);
        ready_.release();
    }

private:
    void send(std::span<const std::uint8_t> datagram) {
        asio::error_code ec;
        tx_.send(asio::buffer(datagram.data(), datagram.size()), 0, ec);
        if (ec) {
            ++stats_.sendErrors;
            stats_.lastSendError = ec;
        }
    }

    udp::socket& tx_;
    PacketRing& ring_;
    PacketsReady& ready_;
    SendStats& stats_;
    streaming::FecEncoder fec_;

    std::atomic<bool> running_{true};
};

struct Options {
    bool enumDevices = false;
    bool enumInterfaces = false;
    std::optional<ma_uint32> deviceIndex;
    std::string deviceName;
    SilentAudio silentAudio;
    double latencyMs = kDefaultLatencyMs;
    streaming::FecConfig fec = kDefaultFec;
    bool testSignal = false;
    bool kernelTimestamps = false;
    std::string networkInterface;
    std::string multicastGroup{streaming::kDefaultAudioGroup};
    unsigned short multicastPort = streaming::kDefaultAudioPort;
    std::string clockGroup{streaming::kDefaultClockGroup};
    unsigned short clockPort = streaming::kDefaultClockPort;
    std::string name = control::defaultName();
};

// Returns an exit code if the program should end here (--help, bad input),
// nothing if it should go on.
std::optional<int> parseOptions(int argc, char** argv, Options& opts) {
    CLI::App app{"Sender"};
    argv = app.ensure_utf8(argv);

    app.add_flag("--enumInputDevices", opts.enumDevices, "List the audio input devices and exit");
    app.add_flag("--enumNetworkInterfaces", opts.enumInterfaces, "List the network interfaces and exit");

    auto* index = app.add_option("-i,--inputDeviceIndex", opts.deviceIndex, "Index of the audio input device");
    app.add_option("--inputDevice", opts.deviceName,
                   "Name of the audio input device, or an unambiguous part of it; the default device if neither is given")
        ->excludes(index);
    app.add_flag("--silentAudio", opts.silentAudio.enabled,
                 "Use a pretend device without any hardware behind it, for tests");
    app.add_option("--silentAudioDrift", opts.silentAudio.driftPpm,
                   "How fast the pretend device's clock runs, in ppm")
        ->check(CLI::Range(-1000.0, 1000.0));
    app.add_option("-L,--latency", opts.latencyMs,
                   "Milliseconds from capture to the receivers' speakers, the same for every receiver")
        ->check(CLI::PositiveNumber);
    app.add_option("--fec", opts.fec.group,
                   "Packets per parity packet: fewer repair more losses, but cost more traffic; 0 sends none")
        ->check(CLI::Range(0, 24) & CLI::Validator([](const std::string& value) {
            return value == "1" ? std::string{"1 would send everything twice; use 2 or more"} : std::string{};
        }, "not 1"));
    app.add_option("--fecStride", opts.fec.stride,
                   "How many consecutive losses parity can repair; more takes longer to repair")
        ->check(CLI::Range(1, 24));
    app.add_flag("--testSignal", opts.testSignal,
                 "Send a 10 ms noise burst at the start of every second instead of the input, for measuring receivers");
    app.add_flag("--kernelTimestamps", opts.kernelTimestamps,
                 "Clock sync: stamp received messages in the kernel, if the system offers it");
    app.add_option("--name", opts.name, "Name of this sender, for receivers to find it; the host name if not given")
        ->check(CLI::Validator([](const std::string& name) {
            return control::validName(name) ? std::string{} : std::string{"not a usable name"};
        }, "NAME"));
    app.add_option("-n,--networkInterface", opts.networkInterface, "Network interface");
    app.add_option("-m,--multicastGroup", opts.multicastGroup, "Multicast group address")
        ->check(CLI::ValidIPV4);
    app.add_option("-p,--multicastPort", opts.multicastPort, "Multicast port");
    app.add_option("--clockGroup", opts.clockGroup, "Multicast group address of the clock sync")
        ->check(CLI::ValidIPV4);
    app.add_option("--clockPort", opts.clockPort, "Multicast port of the clock sync");
    app.set_config("--config", "", "Read options from this file: one per line, as name = value");
    app.allow_config_extras(CLI::config_extras_mode::error);     // a misspelt setting must not pass unnoticed

    // What CLI11_PARSE expands to.
    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& e) {
        return app.exit(e);
    }
    if (opts.fec.enabled() && !streaming::validFec(opts.fec.group, opts.fec.stride)) {
        std::cerr << "--fec times --fecStride must not exceed " << streaming::kMaxFecSpan << "\n";
        return static_cast<int>(CLI::ExitCodes::ValidationError);
    }
    return std::nullopt;
}

// Returns the interface it chose, for the clock sync to use too.
std::optional<net::Interface> openSocket(udp::socket& tx, const Options& opts) {
    const auto chosen = !opts.networkInterface.empty() ? net::find(opts.networkInterface) : net::selectDefault();
    if (!chosen) {
        std::cerr << (!opts.networkInterface.empty() ? "No such interface\n" : "Ambiguous or none; name one explicitly\n");
        return std::nullopt;
    }
    std::cout << "Using network interface " << chosen->name << " " << chosen->address.to_string() << "\n";

    const udp::endpoint group(asio::ip::make_address(opts.multicastGroup), opts.multicastPort);
    net::configureSender(tx, group, *chosen, {.hops = 1, .loopback = true});
    std::cout << "Sender configured\n";
    return chosen;
}

// Two streams on one group, or two clock masters, disturb each other, and
// receivers cannot choose between senders of one name.
void warnAboutConflict(const control::SenderAnnounce& own, const control::Message& message, std::set<std::uint64_t>& warned) {
    const auto* other = std::get_if<control::SenderAnnounce>(&message);
    if (other == nullptr || other->id == own.id) {
        return;
    }
    const bool sameName = other->name == own.name;
    const bool sameGroup = other->audio == own.audio || other->clock == own.clock;
    if ((sameName || sameGroup) && warned.insert(other->id).second) {
        std::cerr << "Another sender" << (sameName ? "" : ", " + other->name + ",")
                  << (sameGroup ? " uses the same multicast groups: give one of them its own --multicastGroup and --clockGroup"
                                : " has the same name: give one of them another --name") << "\n";
    }
}

}  // namespace

int main(int argc, char** argv) {
    Options opts;
    if (const auto exitCode = parseOptions(argc, argv, opts)) {
        return *exitCode;
    }
    if (opts.enumInterfaces) {
        net::printInterfaces(std::cout);
        return 0;
    }

    AudioContext audio;
    if (!audio.init(opts.silentAudio)) {
        std::cerr << "Failed to initialise the audio context\n";
        return exit_code::kAudio;
    }
    if (opts.enumDevices) {
        audio.printCapture(std::cout);
        return 0;
    }
    const auto deviceIndex = audio.selectCapture(opts.deviceIndex, opts.deviceName, std::cerr);
    if (!deviceIndex) {
        return exit_code::kAudio;
    }
    std::cout << "Using audio input device " << audio.captureInfo(*deviceIndex).name << "\n";

    asio::io_context io;
    udp::socket tx(io);
    const auto iface = openSocket(tx, opts);
    if (!iface) {
        return exit_code::kNetwork;
    }

    // The sender is the clock-sync master: its steady clock is master time, so
    // the stamps need no conversion. Binding the socket and joining the group
    // throw on failure.
    const udp::endpoint clockEndpoint(asio::ip::make_address(opts.clockGroup), opts.clockPort);
    std::optional<clocksync::ClockSync> clock;
    try {
        clock.emplace(clocksync::Config{
            .group = clockEndpoint,
            .iface = *iface,
            .nodeId = clocksync::randomNodeId(),
            .useKernelspaceStamps = opts.kernelTimestamps,
        }, clocksync::Role::Master);
    } catch (const std::exception& e) {
        std::cerr << "Failed to set up the clock-sync master: " << e.what() << "\n";
        return exit_code::kNetwork;
    }
    std::cout << "clock-sync master on " << clockEndpoint << "\n";

    AudioRecorder::Config recorderConfig {
        .format = ma_format_s16,
        .channels = 0,      // native
        .sampleRate = 0,    // native: the sender defines the rate
        .periodSizeInFrames = kPeriodSizeInFrames,
        .periods = kNumPeriods,
    };

    PacketRing packetRing;
    PacketsReady ready{0};
    SendStats stats;
    CaptureStats captureStats;

    const auto origin = Clock::now();

    CaptureState state{
        .format = {},           // once the device is open
        .latency = opts.latencyMs / 1000.0,
        .testSignal = opts.testSignal,
        .ring = &packetRing,
        .ready = &ready,
        .stats = &captureStats,
        .origin = origin,
        .originNs = toNanos(origin),
        .session = std::random_device{}(),
    };

    AudioRecorder recorder;
    if (!recorder.open(audio, audio.captureInfo(*deviceIndex).id, recorderConfig, onCapture, &state)) {
        std::cerr << "Failed to open the selected input device\n";
        return exit_code::kAudio;
    }

    // Asking for the native rate should get it untouched. If it did not, a
    // resampler sits between the ADC and the callback, and the timestamps the
    // receiver recovers its clock from would describe the resampler, not the
    // capture hardware.
    if (recorder.sampleRate() != recorder.internalSampleRate()) {
        std::cerr << "Capture device runs at " << recorder.internalSampleRate()
                  << " Hz but delivers " << recorder.sampleRate() << " Hz\n";
        return exit_code::kAudio;
    }
    std::cout << "capture: " << recorder.channels() << " ch s16 @ " << recorder.sampleRate() << " Hz, "
              << "latency " << opts.latencyMs << " ms\n";
    // Repairs only help while the packet is still ahead of its time.
    const double repairMs = 1000.0 * opts.fec.span() * kPeriodSizeInFrames / recorder.sampleRate();
    if (opts.fec.enabled() && repairMs > opts.latencyMs / 2.0) {
        std::cerr << "Repairing a lost packet takes " << repairMs << " ms, more than half of the latency: "
                     "raise --latency, or lower --fec or --fecStride\n";
    }

    // Everything the audio callback touches has to be in place before start().
    if (recorder.channels() > streaming::kMaxChannels) {
        std::cerr << "The input device has " << recorder.channels() << " channels, more than the "
                  << streaming::kMaxChannels << " a packet can carry\n";
        return exit_code::kAudio;
    }
    if (opts.latencyMs / 1000.0 * recorder.sampleRate() > static_cast<double>(kMaxLatencyFrames)) {
        std::cerr << "Receivers can buffer at most " << 1000 * kMaxLatencyFrames / recorder.sampleRate()
                  << " ms at " << recorder.sampleRate() << " Hz: lower --latency\n";
        return exit_code::kAudio;
    }
    state.format = {
        .sampleRate = recorder.sampleRate(),
        .channels = static_cast<std::uint8_t>(recorder.channels()),
    };
    state.signal.configure(recorder.sampleRate(), recorder.channels());
    if (opts.testSignal) {
        std::cout << "sending the test signal instead of the input\n";
    }

    PacketSender sender(tx, packetRing, ready, opts.fec, stats);

    const auto packetPeriod = std::chrono::nanoseconds(
        std::chrono::seconds(kPeriodSizeInFrames)) / recorder.sampleRate();
    std::promise<bool> realtime;
    std::future<bool> realtimeResult = realtime.get_future();
    std::thread worker([&]{
        realtime.set_value(rt::makeCurrentThreadRealtime(packetPeriod, kSendComputation));
        sender.run();
    });
    if (!realtimeResult.get()) {
        std::cerr << "Could not give the send thread real-time priority; it runs at normal priority\n";
    }

    // Before the first stamp, so receivers can lock to master time while the
    // capture device starts.
    clock->start();

    // Unlike the receiver, the worker has to exist before the device starts:
    // it is the consumer the callback hands slots to, so starting first would
    // drop the opening packets. That is what makes this failure path join.
    if (!recorder.start()) {
        std::cerr << "Failed to start the capture device\n";
        sender.stop();
        worker.join();
        return exit_code::kAudio;
    }

    // The main thread only waits for signals; packets never wait for it.
    asio::io_context controlIo;
    const control::SenderAnnounce announcement{
        .id = clocksync::randomNodeId(),
        .audio = udp::endpoint(asio::ip::make_address(opts.multicastGroup), opts.multicastPort),
        .clock = clockEndpoint,
        .sampleRate = recorder.sampleRate(),
        .channels = state.format.channels,
        .latencyUs = static_cast<std::uint32_t>(std::lround(opts.latencyMs * 1000.0)),
        .name = opts.name,
    };
    std::set<std::uint64_t> warned;
    control::ControlChannel channel{controlIo, iface->address.to_string(),
        [&](const control::Message& message, const net::Interface&) { warnAboutConflict(announcement, message, warned); }};
    control::Beacon beacon{controlIo, channel, [&announcement] { return control::Message{announcement}; }};
    channel.start();
    beacon.start();
    std::cout << "announcing the stream as " << opts.name << std::endl;
    runUntilShutdownSignal(controlIo);

    // Producer first, then the consumer it feeds.
    recorder.stop();
    sender.stop();
    worker.join();
    tx.close();
    clock->stop();      // after the last stamp went out

    printSendStats(stats, captureStats);

    return 0;
}
