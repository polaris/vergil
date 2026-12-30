#ifndef FORMAT_PROBE_H
#define FORMAT_PROBE_H

#include <chrono>
#include <optional>

#include "audio_packet.h"
#include "control_loop.h"
#include "stream_source.h"

// Listens on the audio group until a packet tells the stream's format. The
// audio device can only be opened once it is known. Returns nothing if the
// program is to shut down, or if no packet came within `timeout`, when there
// is one. Throws asio::system_error if the socket fails.
[[nodiscard]] std::optional<streaming::StreamFormat> waitForFormat(
    ControlLoop& loop, const StreamSource& source, std::optional<std::chrono::steady_clock::duration> timeout);

#endif  // FORMAT_PROBE_H
