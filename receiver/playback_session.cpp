#include "playback_session.h"

#include <cmath>
#include <future>
#include <iostream>

#include <asio/post.hpp>

#include "exit_codes.h"
#include "stream_defaults.h"
#include "thread_priority.h"

namespace {

// CPU the receive thread needs per packet, at most; for the real-time scheduler.
constexpr auto kReceiveComputation = std::chrono::microseconds(500);

}  // namespace

PlaybackSession::PlaybackSession(ControlLoop& loop, AudioContext& audio, const ma_device_id& device, Gain& gain,
                                 const Config& config)
: loop_{loop}
, config_{config}
, origin_{std::chrono::steady_clock::now()}
, rx_{io_} {
    const streaming::StreamFormat& format = config_.format;

    // Binding the sockets and joining the groups throw on failure.
    try {
        net::configureReceiver(rx_, config_.source.audio, config_.source.iface);
        // A clock-sync slave of the sender: master time is the sender's clock.
        clock_.emplace(clocksync::Config{
            .group = config_.source.clock,
            .iface = config_.source.iface,
            .nodeId = clocksync::randomNodeId(),
            .useKernelspaceStamps = config_.kernelTimestamps,
        }, clocksync::Role::Slave);
    } catch (const std::exception& e) {
        throw StartupError{exit_code::kNetwork, std::string{"Failed to join the stream's multicast groups: "} + e.what()};
    }

    if (!ring_.init(format.bytesPerFrame())) {
        throw StartupError{exit_code::kAudio, "Unsupported frame size: " + std::to_string(format.bytesPerFrame()) + " bytes"};
    }
    playback_.emplace(ring_, reports_, playbackStats_, gain, config_.log != nullptr ? &logQueue_ : nullptr);

    // The stream's channel count: miniaudio maps it to the device's.
    // The device's own rate: the rate loop's resampler converts, not miniaudio's.
    const AudioPlayer::Config playerConfig{
        .format = ma_format_s16,
        .channels = format.channels,
        .sampleRate = 0,
        .periodSizeInFrames = config_.periodSizeInFrames,
        .periods = streaming::kNumPeriods,
    };
    if (!player_.open(audio, device, playerConfig, &onAudio, this)) {
        throw StartupError{exit_code::kAudio, "Failed to open the output device"};
    }

    const unsigned int deviceRate = player_.sampleRate();
    playback_->configure({
        .stream = format,
        .deviceRate = deviceRate,
        .framesPerCallback = player_.internalPeriodSize(),
        .outputLatency = config_.outputLatencyMs / 1000.0,
        .origin = origin_,
    });

    // What two callbacks read, and two packets' worth of time for the next arrival.
    const double ratio = static_cast<double>(format.sampleRate) / deviceRate;
    const auto callbackFrames = static_cast<std::size_t>(std::ceil(player_.internalPeriodSize() * ratio));
    assembler_.emplace(ring_, reports_, stats_, StreamAssembler::Config{
        .format = format,
        .lowWaterFrames = 2 * callbackFrames + 2 * streaming::kPeriodSizeInFrames,
    }, origin_);
    receiver_.emplace(rx_, *assembler_, stats_, *clock_);
    reporter_.emplace(loop_.io(), io_, [this]{ return assembler_->takeSnapshot(); }, playbackStats_, *clock_,
                      format.sampleRate, deviceRate, format.bytesPerFrame(), origin_);
    reporter_->onSnapshot([this](const ReceiverSnapshot& snapshot) { watch(snapshot); });
    if (config_.log != nullptr) {
        logWriter_.emplace(loop_.io(), logQueue_, *config_.log);
    }

    std::cout << "stream: " << +format.channels << " ch s16 @ " << format.sampleRate << " Hz, "
              << "device @ " << deviceRate << " Hz, "
              << "output latency " << config_.outputLatencyMs << " ms\n";
}

PlaybackSession::End PlaybackSession::run() {
    // Before playback, so the mapping can settle while the receiver is silent.
    clock_->start();
    if (!player_.start()) {
        clock_->stop();
        throw StartupError{exit_code::kAudio, "Failed to start the playback device"};
    }
    receiver_->start();
    startReceiveThread();
    reporter_->start();
    if (logWriter_) {
        logWriter_->start();
    }

    // This thread only reports and waits for signals; packets never wait for it.
    if (!loop_.run()) {
        end_ = End::Shutdown;
    }

    reporter_->stop();
    player_.stop();
    if (logWriter_) {
        logWriter_->stop();     // after the audio thread, so the last rows are in
    }
    // From inside the receive thread, which owns the receiver.
    asio::post(io_, [this]{ receiver_->stop(); });
    worker_.join();
    clock_->stop();             // after both of its readers
    loop_.drain();              // before the reporter and its timer go away

    printStats();
    return end_;
}

void PlaybackSession::onAudio(void* user, void* output, ma_uint32 frameCount) {
    const auto now = Playback::Clock::now();    // first, before anything takes time
    auto& self = *static_cast<PlaybackSession*>(user);
    self.playback_->play(static_cast<std::int16_t*>(output), frameCount, now, self.clock_->mapping());
}

void PlaybackSession::startReceiveThread() {
    const auto packetPeriod = std::chrono::nanoseconds(
        std::chrono::seconds(streaming::kPeriodSizeInFrames)) / config_.format.sampleRate;
    std::promise<bool> realtime;
    std::future<bool> realtimeResult = realtime.get_future();
    worker_ = std::thread([this, packetPeriod, &realtime] {
        realtime.set_value(rt::makeCurrentThreadRealtime(packetPeriod, kReceiveComputation));
        io_.run();
    });
    if (!realtimeResult.get()) {
        std::cerr << "Could not give the receive thread real-time priority; it runs at normal priority\n";
    }
}

// Once per reporting interval, on the control thread.
void PlaybackSession::watch(const ReceiverSnapshot& snapshot) {
    if (snapshot.formatChanged) {
        end_ = End::FormatChanged;
        loop_.endPhase();
        return;
    }
    silentIntervals_ = snapshot.window.packets == 0 ? silentIntervals_ + 1 : 0;
    if (silentIntervals_ >= kSilenceLimit) {
        end_ = End::StreamEnded;
        loop_.endPhase();
    }
}

void PlaybackSession::printStats() const {
    std::cerr << "discontinuities " << stats_.discontinuities
              << ", lost packets " << stats_.lostPackets
              << ", lost frames " << stats_.lostFrames
              << ", recovered packets " << stats_.recoveredPackets
              << ", reordered " << stats_.reordered
              << ", late packets " << stats_.latePackets
              << ", duplicates " << stats_.duplicates
              << ", foreign packets " << stats_.foreignPackets
              << ", conceal failures " << stats_.concealFailures
              << ", resyncs " << stats_.resyncs
              << ", ring drops " << stats_.ringDrops
              << ", size mismatches " << stats_.sizeMismatches
              << ", receive errors " << stats_.receiveErrors
              << ", runt packets " << stats_.runtPackets
              << ", bad headers " << stats_.badHeaders
              << ", session changes " << stats_.sessionChanges
              << ", frame count changes " << stats_.frameCountChanges
              << ", underrun frames " << playbackStats_.underrunFrames.load()
              << ", trimmed frames " << playbackStats_.trimmedFrames.load()
              << ", late frames " << playbackStats_.lateFrames.load()
              << ", realigns " << playbackStats_.realigns.load()
              << ", clock steps " << playbackStats_.clockSteps.load()
              << ", log overflows " << playbackStats_.logOverflows.load()
              << "\n";
}
