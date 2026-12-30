#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include <asio.hpp>
#include <CLI/CLI.hpp>

// The audio headers below pull in the miniaudio declarations; the
// implementation block sits outside miniaudio.h's include guard, so it has to
// be compiled here, once.
#define MA_IMPLEMENTATION
#include <miniaudio.h>

#include "audio_context.h"
#include "audio_player.h"
#include "clock_sync.h"
#include "exit_codes.h"
#include "netint.h"
#include "packet_receiver.h"
#include "playout_log.h"
#include "presentation_timeline.h"
#include "rate_loop.h"
#include "receive_stats.h"
#include "resampler.h"
#include "shutdown_signal.h"
#include "stream_assembler.h"
#include "status_reporter.h"
#include "stream_defaults.h"
#include "stream_ring.h"
#include "thread_priority.h"
#include "time_filter.h"

using asio::ip::udp;
using Clock = std::chrono::steady_clock;

using streaming::kBandwidth;
using streaming::kClockGroup;
using streaming::kClockPort;
using streaming::kNumPeriods;
using streaming::kPeriodSizeInFrames;
using streaming::kStartBandwidth;
using streaming::kStartSeconds;

namespace {

constexpr unsigned int kDefaultSampleRate = 48000;

// From the start of a callback to its sound leaving the speaker. Differs per
// device, driver and buffer setting, and miniaudio does not report it
// reliably: measure it, and pass it per receiver.
constexpr double kDefaultOutputLatencyMs = 0.0;

// Further off than this, the receiver re-aligns instead of steering back.
constexpr double kRealignMs = 5.0;

// CPU the receive thread needs per packet, at most; for the real-time scheduler.
constexpr auto kReceiveComputation = std::chrono::microseconds(500);

struct PlaybackState {
    unsigned int deviceRate = 0;
    std::size_t bytesPerFrame = 0;
    std::size_t headroomWindowFrames = 0;   // how long to watch the lowest headroom before reporting it
    double outputLatency = 0.0;         // seconds, callback start to speaker

    StreamRing* ring = nullptr;
    ReportQueue* reports = nullptr;
    PlaybackStats* stats = nullptr;
    const clocksync::ClockSync* clock = nullptr;
    PlayoutQueue* log = nullptr;        // none without --log

    Clock::time_point origin;
    double originSeconds = 0.0;         // origin as clocksync's local time: seconds since the steady epoch

    // Audio thread only.
    TimeFilter timeFilter{};
    PresentationTimeline timeline{};
    std::optional<ClockMapping> mapping;    // the last one read
    double heardLocal = 0.0;            // when this callback is heard, local and master time
    double heardMaster = 0.0;
    RateLoop loop{};
    Resampler resampler{};
    std::int64_t windowMinHeadroom = std::numeric_limits<std::int64_t>::max();
    std::size_t windowFrames = 0;
};

void printReceiveStats(const ReceiveStats& stats, const PlaybackStats& playback) {
    std::cerr << "discontinuities " << stats.discontinuities
              << ", lost packets " << stats.lostPackets
              << ", lost frames " << stats.lostFrames
              << ", reordered " << stats.reordered
              << ", late packets " << stats.latePackets
              << ", duplicates " << stats.duplicates
              << ", foreign packets " << stats.foreignPackets
              << ", conceal failures " << stats.concealFailures
              << ", resyncs " << stats.resyncs
              << ", ring drops " << stats.ringDrops
              << ", size mismatches " << stats.sizeMismatches
              << ", receive errors " << stats.receiveErrors
              << ", runt packets " << stats.runtPackets
              << ", bad headers " << stats.badHeaders
              << ", session changes " << stats.sessionChanges
              << ", frame count changes " << stats.frameCountChanges
              << ", underrun frames " << playback.underrunFrames.load()
              << ", trimmed frames " << playback.trimmedFrames.load()
              << ", late frames " << playback.lateFrames.load()
              << ", realigns " << playback.realigns.load()
              << ", clock steps " << playback.clockSteps.load()
              << ", log overflows " << playback.logOverflows.load()
              << "\n";
}

[[nodiscard]] double trackDeviceClock(PlaybackState& s, ma_uint32 frameCount) {
    const auto t = std::chrono::duration<double>(Clock::now() - s.origin).count();
    // Also true on the first call. miniaudio does not promise a fixed callback
    // size, and the filter assumes one, so it starts over when the size changes.
    if (frameCount != s.timeFilter.framesPerPeriod()) {
        s.timeFilter.configure(kBandwidth, frameCount, s.deviceRate, kStartBandwidth, kStartSeconds);
        s.timeFilter.reset(t);
        s.loop.setFramesPerCallback(frameCount);
    } else {
        s.timeFilter.update(t);
        s.stats->deviceRate.store(s.timeFilter.rate(), std::memory_order_relaxed);
    }
    return s.timeFilter.time();
}

// The ring ran dry: start over. The loop waits until the due frame is in the
// ring again, which also covers a sender that stopped.
void onUnderrun(PlaybackState& s, ma_uint32 frameCount) {
    s.loop.restart();
    s.resampler.reset();
    s.stats->underrunFrames.fetch_add(frameCount, std::memory_order_relaxed);
}

// The rate loop's error (see rate_loop.h): how far the frame due at the
// speaker when this callback is heard lies ahead of the next frame played,
// in sender frames. Nothing until there is a clock mapping and a timeline.
[[nodiscard]] std::optional<double> timingError(PlaybackState& s, double tD) {
    // The seqlock read can fail while the clock-sync thread writes; the last
    // mapping is then a fraction of a second old, which is fine.
    if (const auto mapping = s.clock->mapping()) {
        if (s.mapping && mapping->generation != s.mapping->generation) {
            // A fresh estimate may have jumped: re-align to it.
            s.loop.restart();
            s.resampler.reset();
            s.stats->clockSteps.fetch_add(1, std::memory_order_relaxed);
        }
        s.mapping = mapping;
    }
    if (!s.mapping) {
        return std::nullopt;
    }

    s.heardLocal = s.originSeconds + tD + s.outputLatency;
    s.heardMaster = localToMaster(s.heardLocal, *s.mapping);
    const auto ahead = s.timeline.framesAhead(s.heardMaster, s.ring->readPosition());
    if (!ahead) {
        return std::nullopt;
    }
    return *ahead + s.resampler.inputDistance();
}

// Lowest headroom (ring fill beyond what a read takes) over a window, for the status line.
void trackHeadroom(PlaybackState& s, std::int64_t headroom, ma_uint32 frameCount) {
    s.windowMinHeadroom = std::min(s.windowMinHeadroom, headroom);
    s.windowFrames += frameCount;
    if (s.windowFrames >= s.headroomWindowFrames) {
        s.stats->headroom.store(s.windowMinHeadroom, std::memory_order_relaxed);
        s.windowMinHeadroom = std::numeric_limits<std::int64_t>::max();
        s.windowFrames = 0;
    }
}

void publishLoop(const PlaybackState& s) {
    s.stats->loopPhase.store(static_cast<int>(s.loop.phase()), std::memory_order_relaxed);
    s.stats->correction.store(s.loop.correction(), std::memory_order_relaxed);
    s.stats->delayError.store(s.loop.error(), std::memory_order_relaxed);
    s.stats->realigns.store(s.loop.realigns(), std::memory_order_relaxed);
}

void playSilence(const PlaybackState& s, void* output, ma_uint32 frameCount) {
    std::memset(output, 0, frameCount * s.bytesPerFrame);
}

// Every callback measures how far off its sound will be heard, steers the
// resampling ratio from that (see rate_loop.h), and then reads exactly what
// the resampler needs for this callback.
void onPlayback(void* user, void* output, ma_uint32 frameCount) {
    auto& s = *static_cast<PlaybackState*>(user);
    const double t = trackDeviceClock(s, frameCount);

    for (NetReport report; s.reports->pop(report); ) {
        if (report.restart) {
            s.loop.restart();       // a new stream, a new timeline: re-align
        }
        s.timeline.add(report);
    }

    const auto error = timingError(s, t);
    const auto step = s.loop.update(t, error, s.ring->availableRead(), s.resampler.inputFor(frameCount));
    publishLoop(s);

    if (step.trim > 0) {
        // Only this thread reads, so the fill can only have grown since.
        (void)s.ring->discard(step.trim);
        (step.late ? s.stats->lateFrames : s.stats->trimmedFrames).fetch_add(step.trim, std::memory_order_relaxed);
    }

    if (!step.play) {
        s.resampler.reset();
        s.stats->headroom.store(PlaybackStats::kHeadroomUnknown, std::memory_order_relaxed);
        playSilence(s, output, frameCount);
        return;
    }

    s.resampler.setRatio(step.ratio);
    const std::size_t need = s.resampler.inputFor(frameCount);
    const std::size_t fill = s.ring->availableRead();
    const std::int64_t headroom = static_cast<std::int64_t>(fill) - static_cast<std::int64_t>(need);
    trackHeadroom(s, headroom, frameCount);
    if (need > fill) {
        onUnderrun(s, frameCount);
        playSilence(s, output, frameCount);
        return;
    }

    // Resampled in place: the producer cannot reuse the slots before the commit.
    const Regions in = s.ring->acquireRead(need);
    s.resampler.process(reinterpret_cast<const std::int16_t*>(in.region1().buf), in.region1().len,
                        reinterpret_cast<const std::int16_t*>(in.region2().buf), in.region2().len,
                        static_cast<std::int16_t*>(output), frameCount);
    (void)s.ring->commitRead(need);

    if (s.log && !s.log->push({s.heardLocal, s.heardMaster, s.loop.error(), s.loop.correction()})) {
        s.stats->logOverflows.fetch_add(1, std::memory_order_relaxed);
    }
}

struct Options {
    unsigned int outputDeviceIndex = 0;
    unsigned int senderSampleRate = kDefaultSampleRate;
    unsigned int periodSizeInFrames = kPeriodSizeInFrames;
    double outputLatencyMs = kDefaultOutputLatencyMs;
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
    app.add_option("-s,--senderSampleRate", opts.senderSampleRate, "Sender sample rate")
        ->check(CLI::PositiveNumber);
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

// Returns the interface it chose, for the clock sync to use too.
std::optional<net::Interface> openSocket(udp::socket& rx, const Options& opts) {
    const auto chosen = !opts.networkInterface.empty() ? net::find(opts.networkInterface) : net::selectDefault();
    if (!chosen) {
        std::cerr << (!opts.networkInterface.empty() ? "No such interface\n" : "Ambiguous or none; name one explicitly\n");
        return std::nullopt;
    }
    std::cout << "Using network interface " << chosen->name << " " << chosen->address.to_string() << "\n";

    const udp::endpoint group(asio::ip::make_address(opts.multicastGroup), opts.multicastPort);
    net::configureReceiver(rx, group, *chosen);
    std::cout << "Receiver configured\n";
    return chosen;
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

    asio::io_context io;
    udp::socket rx(io);
    const auto iface = openSocket(rx, opts);
    if (!iface) {
        return exit_code::kNetwork;
    }

    // A clock-sync slave of the sender: master time is the sender's clock.
    // Binding the socket and joining the group throw on failure.
    std::optional<clocksync::ClockSync> clock;
    try {
        clock.emplace(clocksync::Config{
            .group = udp::endpoint(asio::ip::make_address(kClockGroup), kClockPort),
            .iface = *iface,
            .nodeId = clocksync::randomNodeId(),
            .useKernelspaceStamps = opts.kernelTimestamps,
        }, clocksync::Role::Slave);
    } catch (const std::exception& e) {
        std::cerr << "Failed to set up the clock-sync slave: " << e.what() << "\n";
        return exit_code::kNetwork;
    }

    AudioPlayer::Config playerConfig {
        .format = ma_format_s16,
        .channels = 0,     // native
        .sampleRate = 0,   // native: the rate loop's resampler converts, not miniaudio's
        .periodSizeInFrames = opts.periodSizeInFrames,
        .periods = kNumPeriods,
    };

    StreamRing frameRing;
    ReportQueue reports;
    ReceiveStats stats;
    PlaybackStats playbackStats;

    // Opened up front, so a bad path fails before anything starts.
    std::ofstream logFile;
    PlayoutQueue logQueue;
    if (!opts.logPath.empty()) {
        logFile.open(opts.logPath);
        if (!logFile) {
            std::cerr << "Cannot write the log file " << opts.logPath << "\n";
            return exit_code::kFile;
        }
    }

    const auto origin = Clock::now();

    PlaybackState state{
        .outputLatency = opts.outputLatencyMs / 1000.0,
        .ring = &frameRing,
        .reports = &reports,
        .stats = &playbackStats,
        .clock = &*clock,
        .log = logFile.is_open() ? &logQueue : nullptr,
        .origin = origin,
        .originSeconds = toSeconds(sinceEpoch(origin)),
    };

    AudioPlayer player;
    if (!player.open(audio, audio.playbackInfo(opts.outputDeviceIndex).id, playerConfig, onPlayback, &state)) {
        std::cerr << "Failed to open the selected output device\n";
        return exit_code::kAudio;
    }
    const unsigned int deviceRate = player.sampleRate();
    const double nominalRatio = static_cast<double>(opts.senderSampleRate) / deviceRate;
    std::cout << "playback: " << player.channels() << " ch s16 @ " << deviceRate << " Hz, "
              << "sender @ " << opts.senderSampleRate << " Hz, "
              << "output latency " << opts.outputLatencyMs << " ms\n";

    // Everything the audio callback touches has to be in place before start().
    const std::size_t bytesPerFrame = player.bytesPerFrame();
    if (!frameRing.init(bytesPerFrame)) {
        std::cerr << "Unsupported frame size: " << bytesPerFrame << " bytes\n";
        return exit_code::kAudio;
    }
    state.deviceRate = deviceRate;
    state.bytesPerFrame = bytesPerFrame;
    state.headroomWindowFrames = deviceRate;    // one second
    state.resampler.configure(player.channels(), nominalRatio);
    state.loop.configure({
        .nominalRatio = nominalRatio,
        .deviceRate = static_cast<double>(deviceRate),
        .framesPerCallback = opts.periodSizeInFrames,
        .realignFrames = kRealignMs / 1000.0 * opts.senderSampleRate,
    });

    // What two callbacks read, and two packets' worth of time for the next arrival.
    const auto callbackFrames = static_cast<std::size_t>(std::ceil(player.internalPeriodSize() * nominalRatio));
    StreamAssembler assembler(frameRing, reports, stats, {
        .bytesPerFrame = bytesPerFrame,
        .sampleRate = opts.senderSampleRate,
        .lowWaterFrames = 2 * callbackFrames + 2 * kPeriodSizeInFrames,
    }, origin);
    PacketReceiver receiver(rx, assembler, stats, *clock);

    // The main thread only reports and waits for signals; packets never wait for it.
    asio::io_context control;
    StatusReporter reporter(control, io, [&assembler]{ return assembler.takeSnapshot(); }, playbackStats, *clock,
                            opts.senderSampleRate, deviceRate, bytesPerFrame, origin);
    PlayoutLogWriter logWriter(control, logQueue, logFile);

    // Before playback, so the mapping can settle while the receiver is silent.
    clock->start();

    if (!player.start()) {
        std::cerr << "Failed to start the playback device\n";
        return exit_code::kAudio;
    }

    receiver.start();

    const auto packetPeriod = std::chrono::nanoseconds(
        std::chrono::seconds(opts.periodSizeInFrames)) / opts.senderSampleRate;
    std::promise<bool> realtime;
    std::future<bool> realtimeResult = realtime.get_future();
    std::thread worker([&]{
        realtime.set_value(rt::makeCurrentThreadRealtime(packetPeriod, kReceiveComputation));
        io.run();
    });
    if (!realtimeResult.get()) {
        std::cerr << "Could not give the receive thread real-time priority; it runs at normal priority\n";
    }

    reporter.start();
    if (logFile.is_open()) {
        logWriter.start();
    }
    runUntilShutdownSignal(control);
    reporter.stop();

    player.stop();
    if (logFile.is_open()) {
        logWriter.stop();       // after the audio thread, so the last rows are in
    }

    // From inside the io thread, which owns the receiver.
    asio::post(io, [&receiver]{ receiver.stop(); });
    worker.join();
    clock->stop();      // after both of its readers

    printReceiveStats(stats, playbackStats);

    return 0;
}
