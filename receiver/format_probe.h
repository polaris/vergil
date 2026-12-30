#ifndef FORMAT_PROBE_H
#define FORMAT_PROBE_H

#include <optional>

#include "audio_packet.h"
#include "control_loop.h"
#include "stream_source.h"

// Listens on the audio group until a packet tells the stream's format. The
// audio device can only be opened once it is known. Returns nothing if the
// program is to shut down. Throws asio::system_error if the socket fails.
[[nodiscard]] std::optional<streaming::StreamFormat> waitForFormat(ControlLoop& loop, const StreamSource& source);

#endif  // FORMAT_PROBE_H
