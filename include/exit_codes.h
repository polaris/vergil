#ifndef EXIT_CODES_H
#define EXIT_CODES_H

// What the programs return from main(), besides 0 and the command-line
// parser's own codes.
namespace exit_code {

constexpr int kNetwork = 1;    // no usable interface, or a socket or the clock sync failed
constexpr int kAudio = 2;      // no usable audio device, or it failed to open or start
constexpr int kFile = 3;       // a file to write could not be opened
constexpr int kNotFound = 4;   // vergil-ctl: a receiver did not answer

}  // namespace exit_code

#endif  // EXIT_CODES_H
