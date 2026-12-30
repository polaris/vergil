#ifndef STREAM_ASSEMBLER_H
#define STREAM_ASSEMBLER_H

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "audio_packet.h"
#include "fec.h"
#include "receive_stats.h"
#include "servo.h"
#include "stream_ring.h"
#include "time_filter.h"

// Turns datagrams, in whatever order the network delivers them, into one
// gapless run of frames in the ring, and tells the audio thread when each
// packet's first frame is due.
//
// Packets arrive about L before they are heard, so there is time to wait for
// one that is missing: packets behind it are held back until it turns up, or
// until parity packets allow to rebuild it (see fec.h). Only when patience
// runs out, or the ring is about to run dry, does silence take its place.
// Every later frame then still sits at the position it would have had, so the
// presentation timeline runs on undisturbed.
//
// No sockets and no clock of its own: the caller passes the arrival time, so
// tests can drive it. Not thread-safe; everything runs on the receive thread.
class StreamAssembler {
public:
    using Clock = std::chrono::steady_clock;

    struct Config {
        streaming::StreamFormat format;     // packets of any other are not played
        // Below this fill the ring cannot wait for a missing packet any more:
        // what the next callbacks read, plus the time until the next arrival.
        std::size_t lowWaterFrames = 0;
    };

    // Packets remembered, a power of two: 320 ms of 240-frame packets at 48 kHz.
    static constexpr std::uint32_t kWindow = 64;
    // A missing packet counts as lost once this many have overtaken it and
    // this much time has passed. Both, because packets may arrive in bursts:
    // then ten can overtake one within a millisecond.
    // With parity packets in the stream it is as many as a repair may take.
    static constexpr std::uint32_t kReorderPackets = 4;
    static constexpr auto kReorderTime = std::chrono::milliseconds(20);
    // The first packets come in a burst, out of the socket's buffer.
    static constexpr int kWarmupPackets = 10;
    // A second sender on the group is ignored for as long as the first one is
    // heard; a restarted sender is picked up once the old stream is this old.
    static constexpr auto kSessionHold = std::chrono::milliseconds(200);

    StreamAssembler(StreamRing& ring, ReportQueue& reports, ReceiveStats& stats,
                    const Config& config, Clock::time_point origin);

    // One datagram as received. `mapping` is the clock sync's current one, if
    // any; it only serves to report how early packets arrive.
    void onDatagram(std::span<const std::uint8_t> datagram, Clock::time_point arrival,
                    const std::optional<ClockMapping>& mapping);

    // Hands over the current window, starting a new one, with the filter's state.
    [[nodiscard]] ReceiverSnapshot takeSnapshot() noexcept;

private:
    struct Held {
        bool present = false;
        std::uint32_t seq = 0;
        std::uint32_t frames = 0;
        std::uint64_t t = 0;
        std::size_t bytes = 0;
        Clock::time_point arrival{};
    };

    [[nodiscard]] bool acceptSession(const streaming::AudioPacketHeader& header, Clock::time_point arrival);
    void startAt(std::uint32_t seq);
    void lostTrack();

    [[nodiscard]] Held& slot(std::uint32_t seq) noexcept { return held_[seq % kWindow]; }
    [[nodiscard]] bool has(std::uint32_t seq) noexcept;
    [[nodiscard]] std::uint8_t* payloadOf(std::uint32_t seq) noexcept;
    void hold(const streaming::AudioPacketHeader& header, std::span<const std::uint8_t> payload,
              Clock::time_point arrival);

    // A parity packet whose group still misses something.
    struct Parity {
        bool pending = false;
        streaming::AudioPacketHeader header;
        std::vector<std::uint8_t> payload;
    };
    static constexpr std::size_t kParities = 8;

    void onParity(const streaming::AudioPacketHeader& header, std::span<const std::uint8_t> payload);
    void repair(Clock::time_point now);
    void repair(Parity& parity, Clock::time_point now);

    void release(Clock::time_point now);
    [[nodiscard]] bool outOfPatience(Clock::time_point now) noexcept;
    void deliver(const Held& packet);
    void conceal();

    void trackTiming(Clock::time_point arrival, const streaming::AudioPacketHeader& header);
    void trackLead(Clock::time_point arrival, std::uint64_t stamp, const std::optional<ClockMapping>& mapping);

    StreamRing& ring_;
    ReportQueue& reports_;
    ReceiveStats& stats_;
    const Config config_;
    const Clock::time_point origin_;

    std::array<Held, kWindow> held_{};
    std::vector<std::uint8_t> payloads_;    // kWindow slots of kMaxAudioPayload

    std::array<Parity, kParities> parities_;
    std::size_t nextParity_ = 0;
    std::uint32_t patience_ = kReorderPackets;

    TimeFilter filter_;
    ReceiveWindow window_;

    int warmupPackets_ = kWarmupPackets;
    std::optional<std::uint32_t> session_;
    Clock::time_point lastArrival_{};       // of the current session
    std::uint32_t expected_ = 0;            // the next packet to deliver
    std::uint32_t newest_ = 0;              // the highest sequence number seen
    std::uint32_t framesPerPacket_ = 0;
    bool concealing_ = false;               // the last packet delivered was silence
    bool restartPending_ = false;           // the next report starts a new timeline
    bool formatChanged_ = false;
};

#endif  // STREAM_ASSEMBLER_H
