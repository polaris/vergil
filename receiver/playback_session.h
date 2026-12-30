#ifndef PLAYBACK_SESSION_H
#define PLAYBACK_SESSION_H

#include <chrono>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <thread>

#include <asio/io_context.hpp>
#include <asio/ip/udp.hpp>

#include "audio_context.h"
#include "audio_packet.h"
#include "audio_player.h"
#include "clock_sync.h"
#include "control_loop.h"
#include "gain.h"
#include "packet_receiver.h"
#include "playback.h"
#include "playout_log.h"
#include "receive_stats.h"
#include "status_reporter.h"
#include "stream_assembler.h"
#include "stream_ring.h"
#include "stream_source.h"

// A failure that ends the program, with its exit code (exit_codes.h).
class StartupError : public std::runtime_error {
public:
    StartupError(int exitCode, const std::string& what)
    : std::runtime_error{what}
    , exitCode_{exitCode} {
    }

    [[nodiscard]] int exitCode() const noexcept { return exitCode_; }

private:
    int exitCode_;
};

// Plays one stream of one format, from opening the audio device to closing
// it. Large, because the ring is inside: keep it on the heap.
class PlaybackSession {
public:
    struct Config {
        StreamSource source;
        streaming::StreamFormat format;
        unsigned int periodSizeInFrames = 0;
        double outputLatencyMs = 0.0;
        bool kernelTimestamps = false;
        std::ostream* log = nullptr;    // the playout log, if any
    };

    // Why run() returned.
    enum class End {
        Shutdown,           // a signal
        FormatChanged,      // the sender now sends another rate or channel count
        StreamEnded,        // no packets for kSilenceLimit
    };

    static constexpr int kSilenceLimit = 5;     // reporting intervals, so seconds

    // Opens everything and starts nothing. Throws StartupError.
    PlaybackSession(ControlLoop& loop, AudioContext& audio, const ma_device_id& device, Gain& gain,
                    const Config& config);

    PlaybackSession(const PlaybackSession&) = delete;
    PlaybackSession& operator=(const PlaybackSession&) = delete;

    // Plays until something ends it, then stops all threads.
    [[nodiscard]] End run();

private:
    // AudioPlayer::DataCallback; `user` is the PlaybackSession.
    static void onAudio(void* user, void* output, ma_uint32 frameCount);

    void startReceiveThread();
    void watch(const ReceiverSnapshot& snapshot);
    void printStats() const;

    ControlLoop& loop_;
    const Config config_;
    const std::chrono::steady_clock::time_point origin_;

    StreamRing ring_;
    ReportQueue reports_;
    PlayoutQueue logQueue_;
    ReceiveStats stats_;
    PlaybackStats playbackStats_;

    asio::io_context io_;           // the receive thread's
    asio::ip::udp::socket rx_;
    std::optional<clocksync::ClockSync> clock_;
    std::optional<Playback> playback_;
    AudioPlayer player_;            // after everything its callback touches
    std::optional<StreamAssembler> assembler_;
    std::optional<PacketReceiver> receiver_;
    std::optional<StatusReporter> reporter_;
    std::optional<PlayoutLogWriter> logWriter_;
    std::thread worker_;

    End end_ = End::Shutdown;
    int silentIntervals_ = 0;
};

#endif  // PLAYBACK_SESSION_H
