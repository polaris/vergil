#ifndef STREAM_RING_H
#define STREAM_RING_H

#include <cstddef>

#include "frame_ring.h"
#include "presentation_timeline.h"
#include "spsc_ring.h"

// What the receive thread hands to the audio thread.

// Frames wait here from arrival until their presentation time, about the
// sender's latency L: ~340 ms at 48 kHz, enough for L up to about 300 ms.
constexpr std::size_t kRingFrames = 16384;
using StreamRing = FrameRing<kRingFrames>;

// One (t, k) point per packet for the presentation timeline. Room for the
// burst that follows when a network stall ends.
using ReportQueue = SpscRing<NetReport, 128>;

#endif  // STREAM_RING_H
