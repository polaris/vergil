#ifndef STREAM_RING_H
#define STREAM_RING_H

#include <cstddef>

#include "frame_ring.h"
#include "presentation_timeline.h"
#include "spsc_ring.h"

// What the receive thread hands to the audio thread.

// Frames wait here from arrival until their presentation time, about the
// sender's latency L: ~680 ms at 48 kHz.
constexpr std::size_t kRingFrames = 32768;
using StreamRing = FrameRing<kRingFrames>;

// One (t, k) point per packet for the presentation timeline. Room for the
// burst that follows when a network stall ends.
using ReportQueue = SpscRing<NetReport, 128>;

// Room to leave in the ring, for packets that arrive in a burst or that were
// held back behind a missing one.
constexpr std::size_t kSpareFrames = 4096;

// The largest latency a receiver can buffer: ~600 ms at 48 kHz.
constexpr std::size_t kMaxLatencyFrames = kRingFrames - kSpareFrames;
static_assert(PresentationTimeline::kCapacity * 240 >= kMaxLatencyFrames, "the timeline has to reach back as far as the ring");

#endif  // STREAM_RING_H
