# Vergil

Low-latency, synchronized audio streaming over LAN multicast, written in C++20.

One **sender** captures audio from an input device and multicasts it as UDP packets. Any number of **receivers** play it, all at the same moment: each packet carries a presentation time on the sender's clock, every receiver locks to that clock with a PTP-style protocol, and an adaptive resampler steers playback so that each frame leaves the speaker exactly when it is due. Vergil runs on macOS, Linux and Windows.

Receivers find the sender by themselves, repair lost packets, and can be turned up and down over the network, so a few Raspberry Pis with speakers make a multiroom system.

## How it works

```
 sender                                         receiver (one or many)
┌──────────────────────────────┐               ┌────────────────────────────────────┐
│ capture ─► time filter (DLL) │   audio       │ packets ─► frame ring              │
│     │      stamps t = capture│ ─────────────►│              │                     │
│     │      + latency L       │ 239.255.0.1   │ presentation timeline (t ↔ frame)  │
│     ▼                        │   :12345      │              │                     │
│ packet ring ─► send thread   │               │ rate loop ─► resampler ─► device   │
│                              │   clock sync  │              ▲                     │
│ clock-sync master            │ ◄────────────►│ clock-sync slave (offset, delay)   │
└──────────────────────────────┘ 239.255.0.2   └────────────────────────────────────┘
                                   :12346
```

- **Clock sync.** The sender is the clock master. Receivers exchange Sync, DelayReq and DelayResp messages with it, as in PTP, and a servo estimates the offset to the master clock. When an exchange took longer than usual, the servo ignores as much of its error as the extra time can explain. Receive timestamps are taken in user space by default; with `--kernelTimestamps` they come from the kernel where the platform offers it (`SO_TIMESTAMPNS` on Linux, `SO_TIMESTAMP_MONOTONIC` on macOS, `SIO_TIMESTAMPING` on Windows).
- **Time filters.** Audio callbacks arrive with jitter. A delay-locked loop (DLL) smooths the callback times of the sender's capture device and the receiver's playback device into clean, drift-tracking clocks.
- **Presentation time.** The sender stamps each packet with the time its first frame should leave the speakers: the capture time plus a fixed latency `L` (100 ms by default). This is the same moment for every receiver.
- **Adaptive resampling.** On each callback, the receiver works out which input frame should be playing now, compares it with the frame about to be played, and adjusts the resampling ratio by at most ±0.5 %. A windowed-sinc resampler with fractional position tracking applies the ratio. Errors larger than 5 ms trigger a re-alignment instead of a slow correction.
- **Loss repair.** After every fourth packet, the sender adds a parity packet (XOR, interleaved over two groups). A receiver can rebuild any single lost packet and any two in a row from it. Packets that arrive out of order are put back in order.
- **Discovery and control.** Senders and receivers announce themselves once per second on a third multicast group, `239.255.0.3:12347`. Receivers take the stream's address from there, and `vergil-ctl` sets their volume.
- **Real-time friendly.** The audio threads do not lock or allocate. Data moves between threads through lock-free single-producer/single-consumer rings, and the audio and network threads ask the OS for real-time priority.

The control loops follow Fons Adriaensen's papers:

- [Using a DLL to filter time](https://kokkinizita.linuxaudio.org/papers/usingdll.pdf)
- [Controlling adaptive resampling](https://kokkinizita.linuxaudio.org/papers/adapt-resamp.pdf)

## Requirements

- A C++20 compiler (Clang, GCC or MSVC)
- CMake 3.21 or later
- [Conan 2](https://conan.io) to install the dependencies: [Asio](https://think-async.com/Asio/), [miniaudio](https://miniaud.io), [CLI11](https://github.com/CLIUtils/CLI11) and [Catch2](https://github.com/catchorg/Catch2)
- A network that carries IPv4 multicast between sender and receivers
- Optional: Python 3 for clang-tidy, the smoke test, the CodeTour generator and the playout comparison tool (which also needs NumPy)
- Optional: [Typst](https://typst.app) for the documents in [`docs/`](docs)

## Building

```sh
# 1. Install dependencies and generate the toolchain and presets
conan install . --output-folder=build --build=missing -s build_type=Release

# 2. Configure
cmake --preset conan-release -DVERGIL_NATIVE_ARCH=ON

# 3. Build
cmake --build --preset conan-release

# 4. Run the tests
ctest --preset conan-release --output-on-failure
```

With a single-config generator (Makefiles, Ninja), the binaries end up in `build/build/Release/<target>/`, for example `build/build/Release/sender/vergil-sender`. `cmake --install build/build/Release` copies them to `/usr/local/bin`.

### CMake options

| Option | Default | Effect |
| --- | --- | --- |
| `VERGIL_NATIVE_ARCH` | `OFF` | Optimizes release builds for the host CPU (`-march=native`). The binaries are not portable. |
| `VERGIL_WARNINGS_AS_ERRORS` | `OFF` | Treats compiler warnings as errors. |
| `VERGIL_SANITIZE_THREAD` | `OFF` | Builds with ThreadSanitizer. For development only; use a separate build directory. Not supported with MSVC. |
| `VERGIL_CLANG_TIDY_EXE` | auto | Path to clang-tidy. By default it is found in `.venv`, then in `PATH`. |

Release builds use link-time optimization when the toolchain supports it.

## Usage

### Quick start

```sh
vergil-sender                      # on the host with the audio input
vergil-receiver                    # on every host with speakers
```

Both use the default audio device. The receiver looks for a sender, plays its stream, and looks for the next one when the stream ends, so it does not matter which starts first. The packets carry the sample rate and channel count; a receiver needs no settings for them. Stop either program with Ctrl+C.

To choose devices and interfaces, list them first:

```sh
vergil-sender   --enumInputDevices
vergil-receiver --enumOutputDevices
vergil-sender   --enumNetworkInterfaces

vergil-sender   --inputDevice "USB Audio" -n en0
vergil-receiver --outputDevice "Headphones" --name kitchen
```

A part of a device's name is enough if only one device matches. On a host with more than one network, the sender needs `-n`; a receiver uses the interface it hears the sender on.

### Volume

```sh
vergil-ctl list                    # senders and receivers on the network
vergil-ctl volume kitchen 40       # percent
vergil-ctl mute all
vergil-ctl unmute all
```

A receiver starts at `--volume` and does not remember later changes. The control channel has no authentication: anyone on the network can use it.

### Setting the output latency

Sound leaves the speaker some milliseconds after the audio callback, and how many depends on the device. Receivers with different devices only play together once each knows its own value. `vergil-calibrate` measures it with a microphone:

```sh
vergil-sender --testSignal                     # a noise burst every second instead of the input
vergil-calibrate --inputDevice "Microphone"    # on any host in the network
```

It listens to one receiver after the other, mutes the rest meanwhile, and suggests an `outputLatency` for each. It also shows how far apart the speakers are, so a second run checks the result. Use the same microphone at the same distance from every speaker: its own latency is then the same in all values and does no harm. `-r kitchen` measures one receiver only.

### Running as a service

On Linux, `sudo cmake --install build/build/Release` also installs systemd units and their settings:

```sh
sudo nano /etc/vergil/receiver.toml            # name, device, outputLatency ...
sudo systemctl daemon-reload
sudo systemctl enable --now vergil-receiver    # or vergil-sender
journalctl -u vergil-receiver -f
```

The settings files hold the long options without the dashes, one per line. An unknown name is an error. Installing again keeps files that are already there. The services run as a user of their own in the `audio` group and talk to ALSA directly, so a desktop sound server must not occupy the device.

### Several senders

Two streams need groups of their own, and names to tell them apart:

```sh
vergil-sender --name studio
vergil-sender --name attic --multicastGroup 239.255.1.1 --clockGroup 239.255.1.2
vergil-receiver --sender attic
```

### Sender options

| Option | Default | Description |
| --- | --- | --- |
| `-i, --inputDeviceIndex` | default device | Index of the audio input device |
| `--inputDevice` | default device | Its name, or an unambiguous part of it |
| `-L, --latency` | `100` | Milliseconds from capture to the receivers' speakers, the same for every receiver. At most about 600 ms at 48 kHz, the receiver's buffer. |
| `--fec` | `4` | Packets per parity packet. Fewer repair more losses but cost more traffic; `0` sends none. |
| `--fecStride` | `2` | How many consecutive losses parity can repair |
| `--testSignal` | off | Sends a 10 ms noise burst at the start of every second instead of the input, for measurements |
| `--name` | host name | How receivers find this sender |
| `-n, --networkInterface` | auto | Network interface to send on. Required if more than one interface qualifies. |
| `-m, --multicastGroup`, `-p, --multicastPort` | `239.255.0.1`, `12345` | Multicast group and port for audio |
| `--clockGroup`, `--clockPort` | `239.255.0.2`, `12346` | Multicast group and port for clock sync |

### Receiver options

| Option | Default | Description |
| --- | --- | --- |
| `-o, --outputDeviceIndex` | default device | Index of the audio output device |
| `--outputDevice` | default device | Its name, or an unambiguous part of it |
| `--outputLatency` | `0` | Milliseconds from the audio callback to the sound leaving the speaker; see [above](#setting-the-output-latency) |
| `--name` | host name | Name for `vergil-ctl` |
| `--sender` | first one found | Name of the sender to play |
| `--volume` | `100` | Volume to start with, in percent |
| `-f, --periodSizeInFrames` | `240` | Period size in frames |
| `--log` | none | Writes a CSV row per callback: when it is heard and how far off it plays |
| `-n, --networkInterface` | auto | Network interface; by default the one a sender is heard on |
| `-m`, `-p`, `--clockGroup`, `--clockPort` | from the sender | As for the sender. With any of these, the receiver does not look for a sender. |

### Options of both

| Option | Description |
| --- | --- |
| `--config` | Reads options from a file |
| `--kernelTimestamps` | Clock sync: use kernel receive timestamps where available. Turn it on on all nodes or on none: if only one side uses kernel stamps, the path delay is measured asymmetrically, which biases the clock offset. |
| `--silentAudio` | Uses a pretend device without hardware, for tests; `--silentAudioDrift` sets how far its clock is off, in ppm |

Sender and receivers must speak the same protocol version; a receiver says so if they do not.

On Linux, real-time thread priority needs `CAP_SYS_NICE` or a suitable `rtprio` limit; the systemd units set one. Without it the threads keep their normal priority and the programs still run.

### Exit codes

| Code | Meaning |
| --- | --- |
| `0` | Success |
| `1` | Network error: no usable interface, or a socket or the clock sync failed |
| `2` | Audio error: no usable device, or it failed to open or start |
| `3` | A file to write could not be opened |
| `4` | `vergil-ctl`, `vergil-calibrate`: a sender or receiver did not answer or is not usable |
| `5` | `vergil-calibrate`: interrupted before it had a result |

Values above 100 come from the command-line parser: a wrong option, or a settings file that is missing or has an unknown entry.

## Measuring synchronization

To see how closely receivers on **one host** play together:

```sh
vergil-sender   --testSignal
vergil-receiver -o 1 --name a --log a.csv
vergil-receiver -o 2 --name b --log b.csv

python3 tools/compare_playout.py a.csv b.csv
```

On a single host, local time and master time are the same, so the script can separate each receiver's clock-sync error from its rate-loop error and report the offset between receivers over time. Output latency does not appear in the logs; `vergil-calibrate` includes it.

`tools/smoke_test.py` does the same without audio hardware and fails if a receiver loses packets, runs dry or plays out of step:

```sh
python3 tools/smoke_test.py --bin-dir build/build/Release -n en0
```

It needs a host that is not busy. When other programs hold up threads for tens of milliseconds, the test fails for that reason alone.

## Project layout

| Path | Contents |
| --- | --- |
| [`sender/`](sender) | Capture, packetizing and the clock-sync master |
| [`receiver/`](receiver) | Finding a sender, reception, playback, and the status line |
| [`clocksync/`](clocksync) | PTP-style clock synchronization: messages, servo and timestamped sockets |
| [`streaming/`](streaming) | Audio packet format, loss repair, and putting received packets back in order |
| [`control/`](control) | Announcements and volume control over the network |
| [`ctl/`](ctl) | `vergil-ctl` |
| [`calibrate/`](calibrate) | `vergil-calibrate` and its analysis of recordings |
| [`netint/`](netint) | Network interface enumeration and multicast socket setup |
| [`include/`](include) | Shared headers: lock-free rings, time filter, resampler, rate loop and more |
| [`tests/`](tests) | Catch2 unit tests |
| [`tools/`](tools) | Smoke test, `compare_playout.py` and the clang-tidy report script |
| [`packaging/`](packaging) | systemd units and commented settings files |
| [`docs/`](docs) | System handbook and code tour, in German, as Typst sources |
| [`dll/`](dll) | Experiment that applies the DLL time filter to a playback device's callbacks |
| [`clocksync-demo/`](clocksync-demo) | Runs clock sync on its own, as master or slave |
| [`netint-demo/`](netint-demo) | Lists interfaces and opens a multicast sender and receiver |

## Development

### clang-tidy

The checks are configured in [`.clang-tidy`](.clang-tidy). The commands below install the pinned clang-tidy into `.venv`, where CMake finds it without activating the venv.

```sh
python3 -m venv .venv
.venv/bin/pip install -r requirements-dev.txt     # Windows: .venv\Scripts\pip
cmake --preset conan-release

# Checks all sources and writes a report, each warning once, to build/build/Release/clang-tidy.log
cmake --build --preset conan-release --target clang-tidy
```

The target needs a Makefile or Ninja generator. On Windows, add `-c tools.cmake.cmaketoolchain:generator=Ninja` to the `conan install` step and run from a Developer Command Prompt.

### Documents

The handbook explains the system and its design; the tour walks through the code and the configuration, station by station. Both quote the sources, so they are built from the repository root:

```sh
typst compile --root . docs/handbuch/handbuch.typ
typst compile --root . docs/tour/tour.typ
```

The tour is also available as a [CodeTour](https://marketplace.visualstudio.com/items?itemName=vsls-contrib.codetour) for VS Code in `.tours/vergil.tour`. It is generated by `docs/tour/codetour.py`, which stops if a place in the code that the tour points at no longer exists.

## License

Vergil is licensed under the [GNU General Public License v3.0](LICENSE).
