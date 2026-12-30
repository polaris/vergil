#!/usr/bin/env python3
"""Runs a sender and some receivers on this host, without audio hardware, and
checks that the receivers find the sender, lose nothing and play in step, and
that vergil-ctl reaches them.

On one host the receivers' local time is the sender's, so a playout log shows
each one's true timing error, clock-sync error included (see playout_log.h).
Needs only the Python standard library.

    smoke_test.py --bin-dir build/build/Release
    smoke_test.py --bin-dir build/build/Release -n en0 --seconds 60

Extra arguments for the sender or the receivers go in one string:

    smoke_test.py --bin-dir ... --sender-args="--latency 50"
"""

import argparse
import csv
import itertools
import os
import re
import shlex
import signal
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def find(bin_dir, *names):
    for name in names:
        for path in (bin_dir / name, *bin_dir.glob(f"*/{name}")):
            if path.is_file():
                return str(path)
    sys.exit(f"none of {', '.join(names)} found below {bin_dir}")


def true_errors(path, settle):
    """(local time, true error in us) per callback, once the loops have settled."""
    with open(path, newline="") as f:
        rows = [(float(r["heard_local_s"]), float(r["heard_master_s"]), float(r["error_us"])) for r in csv.DictReader(f)]
    if not rows:
        return []
    start = rows[0][0] + settle
    return [(local, (local - master) * 1e6 + error) for local, master, error in rows if local >= start]


def counters(text):
    """The receiver's last line: 'discontinuities 0, lost packets 0, ...'."""
    lines = [line for line in text.splitlines() if line.startswith("discontinuities ")]
    if not lines:
        return {}
    return {m[1]: int(m[2]) for m in re.finditer(r"([a-z ]+?) (\d+)(?:, |$)", lines[-1])}


def check_control(ctl, receivers):
    """Lists everything, and turns the first receiver down. Returns what went wrong."""
    listed = subprocess.run([*ctl, "list"], capture_output=True, text=True, timeout=20).stdout
    print(listed.rstrip())
    failures = [f"vergil-ctl list does not show {name}" for name in ("smoke-test", *receivers) if name not in listed]
    if listed.count("playing smoke-test") != len(receivers):
        failures.append("not every receiver found the sender and plays its stream")
    result = subprocess.run([*ctl, "volume", receivers[0], "40"], capture_output=True, text=True, timeout=20)
    if result.returncode != 0 or "volume 40" not in result.stdout:
        failures.append(f"vergil-ctl volume: {result.stdout}{result.stderr}")
    if subprocess.run([*ctl, "mute", "nobody"], capture_output=True, timeout=20).returncode != 4:
        failures.append("vergil-ctl mute did not report a missing receiver")
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bin-dir", type=Path, required=True, help="directory with the built programs")
    parser.add_argument("-n", "--interface", help="network interface, if there is more than one")
    parser.add_argument("--receivers", type=int, default=2)
    parser.add_argument("--seconds", type=float, default=15.0, help="how long to play (default 15)")
    parser.add_argument("--settle", type=float, default=6.0, help="seconds to leave out at the start (default 6)")
    parser.add_argument("--max-offset", type=float, default=500.0,
                        help="largest allowed mean offset between receivers, in us (default 500)")
    parser.add_argument("--max-lost", type=int, default=0, help="lost packets allowed per receiver (default 0)")
    parser.add_argument("--sender-args", default="", help="more arguments for the sender")
    parser.add_argument("--receiver-args", default="", help="more arguments for the receivers")
    parser.add_argument("--receiver-prefix", default="",
                        help="command to run the receivers with, such as 'ip netns exec rx'")
    args = parser.parse_args()

    load, cores = os.getloadavg()[0], os.cpu_count()
    if load > cores / 2:
        print(f"warning: the load is {load:.0f} on {cores} cores; timing results mean little on a busy host")

    network = ["-n", args.interface] if args.interface else []
    sender = find(args.bin_dir, "vergil-sender", "sender")
    receiver = find(args.bin_dir, "vergil-receiver", "receiver")
    ctl = find(args.bin_dir, "vergil-ctl")

    with tempfile.TemporaryDirectory() as tmp:
        logs = [Path(tmp) / f"receiver{i}.csv" for i in range(args.receivers)]
        outputs = [open(Path(tmp) / f"{name}.txt", "w+") for name in ["sender", *(p.stem for p in logs)]]
        commands = [[sender, "--silentAudio", "--testSignal", "--name", "smoke-test", *network, *shlex.split(args.sender_args)]]
        prefix = shlex.split(args.receiver_prefix)
        # Every device's clock runs a little off, each by its own amount.
        commands += [[*prefix, receiver, "--silentAudio", "--silentAudioDrift", str(drift), "--log", str(p), "--name", p.stem, *network,
                      *shlex.split(args.receiver_args)] for p, drift in zip(logs, itertools.cycle([60, -80, 25, -15]))]
        processes = [subprocess.Popen(c, stdout=o, stderr=subprocess.STDOUT) for c, o in zip(commands, outputs)]
        try:
            deadline = time.monotonic() + args.seconds
            time.sleep(min(4.0, args.seconds / 2))
            control = check_control([*shlex.split(args.receiver_prefix), ctl, *network], [p.stem for p in logs])
            while time.monotonic() < deadline and all(p.poll() is None for p in processes):
                time.sleep(0.1)
        finally:
            # Receivers first, so the end of the stream does not count as loss.
            for p in reversed(processes):
                p.send_signal(signal.SIGINT)
            codes = [p.wait(timeout=10) for p in processes]

        texts = []
        for o in outputs:
            o.seek(0)
            texts.append(o.read())
        errors = [true_errors(p, args.settle) for p in logs]

    failures = control + [f"{c[0]} ended with exit code {code}" for c, code in zip(commands, codes) if code != 0]
    for i, (text, error) in enumerate(zip(texts[1:], errors)):
        count = counters(text)
        shown = {k: v for k, v in count.items() if v}
        if len(error) < 100:
            failures.append(f"receiver {i} played only {len(error)} callbacks after settling")
            continue
        values = [e for _, e in error]
        print(f"receiver {i}: true error {statistics.fmean(values):+8.1f} us, sd {statistics.pstdev(values):6.1f} us, "
              f"{len(values)} callbacks; {shown}")
        if count.get("lost packets", 0) > args.max_lost:
            failures.append(f"receiver {i} lost {count['lost packets']} packets")
        for name in ("underrun frames", "realigns", "resyncs", "bad headers", "size mismatches"):
            if count.get(name, 0) > 0 and args.max_lost == 0:
                failures.append(f"receiver {i}: {count[name]} {name}")

    means = [statistics.fmean(e for _, e in error) for error in errors if error]
    if len(means) == args.receivers and len(means) > 1:
        spread = max(means) - min(means)
        print(f"largest mean offset between receivers: {spread:.1f} us")
        if spread > args.max_offset:
            failures.append(f"receivers are {spread:.1f} us apart, more than {args.max_offset:.0f}")

    if failures:
        print("\nFAILED\n  " + "\n  ".join(failures))
        for command, text in zip(commands, texts):
            print(f"\n--- {' '.join(command)}\n{text[-3000:]}")
        sys.exit(1)
    print("ok")


if __name__ == "__main__":
    main()
