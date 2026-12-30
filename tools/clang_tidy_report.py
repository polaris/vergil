#!/usr/bin/env python3
"""Runs clang-tidy on every file in a compilation database and writes a report.

A header's warnings come once per translation unit that includes it, so the
report lists each warning once, grouped by file and sorted by line, after a
count per check and per file. Checks are configured in .clang-tidy. The build
target clang-tidy runs this script with the right arguments:

    cmake --build --preset conan-release --target clang-tidy
"""

import argparse
import json
import os
import re
import subprocess
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# path:line:col: level: message [check]. The path may hold colons on Windows.
DIAGNOSTIC = re.compile(
    r"^(?P<path>.+?):(?P<line>\d+):(?P<col>\d+): (?P<level>warning|error|note): "
    r"(?P<message>.*?)(?: \[(?P<check>[^\]]+)\])?$")


def sources(build_dir):
    with open(build_dir / "compile_commands.json") as f:
        entries = json.load(f)
    paths = {str(Path(e["directory"], e["file"]).resolve()) for e in entries}
    return sorted(paths)


def run(clang_tidy, build_dir, path):
    result = subprocess.run([clang_tidy, "-p", str(build_dir), "--quiet", path],
                            capture_output=True, text=True)
    return path, result


def parse(output):
    """Splits clang-tidy output into warnings and errors, each with its source
    excerpt and notes."""
    diagnostics = []
    for line in output.splitlines():
        m = DIAGNOSTIC.match(line)
        if m and m["level"] != "note":
            diagnostics.append({
                "path": display_path(m["path"]),
                "line": int(m["line"]),
                "col": int(m["col"]),
                "level": m["level"],
                "message": m["message"],
                "check": m["check"] or "",
                "text": [line],
            })
        elif diagnostics:
            diagnostics[-1]["text"].append(line)
    return diagnostics


def display_path(path):
    path = Path(path).resolve()
    try:
        return path.relative_to(ROOT).as_posix()
    except ValueError:
        return str(path)


def version(clang_tidy):
    output = subprocess.run([clang_tidy, "--version"], capture_output=True, text=True).stdout
    m = re.search(r"version (\d+\.\d+\.\d+)", output)
    return m[1] if m else "unknown"


def pinned_version():
    try:
        text = (ROOT / "requirements-dev.txt").read_text()
    except OSError:
        return None
    m = re.search(r"^clang-tidy==(\d+\.\d+\.\d+)", text, re.MULTILINE)
    return m[1] if m else None


def write_report(out, found, pinned, units, diagnostics, failures):
    files = Counter(d["path"] for d in diagnostics)
    checks = Counter(d["check"] for d in diagnostics)
    errors = sum(d["level"] == "error" for d in diagnostics)

    out.write(f"clang-tidy {found}: {len(diagnostics)} diagnostics ({errors} errors) "
              f"in {len(files)} files, {units} translation units checked\n")
    if pinned and pinned != found:
        out.write(f"requirements-dev.txt pins clang-tidy {pinned}, so findings may differ\n")

    out.write("\nPer check\n")
    for check, n in checks.most_common():
        out.write(f"{n:6d}  {check}\n")
    out.write("\nPer file\n")
    for path, n in files.most_common():
        out.write(f"{n:6d}  {path}\n")

    for path, result in failures:
        out.write(f"\n{'=' * 80}\nclang-tidy failed on {display_path(path)} "
                  f"(exit code {result.returncode})\n{'=' * 80}\n{result.stderr}")

    current = None
    for d in diagnostics:
        if d["path"] != current:
            current = d["path"]
            out.write(f"\n{'=' * 80}\n{current}\n{'=' * 80}\n")
        out.write("\n".join(d["text"]) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--clang-tidy", default="clang-tidy", help="clang-tidy executable")
    parser.add_argument("-p", dest="build_dir", type=Path, required=True,
                        help="build directory holding compile_commands.json")
    parser.add_argument("-o", dest="output", type=Path, required=True, help="report file to write")
    parser.add_argument("-j", dest="jobs", type=int, default=os.cpu_count(), help="parallel clang-tidy runs")
    args = parser.parse_args()

    units = sources(args.build_dir)
    unique = {}
    failures = []
    with ThreadPoolExecutor(args.jobs) as pool:
        for path, result in pool.map(lambda p: run(args.clang_tidy, args.build_dir, p), units):
            diagnostics = parse(result.stdout)
            # A non-zero exit without an error diagnostic means clang-tidy itself failed.
            if result.returncode != 0 and not any(d["level"] == "error" for d in diagnostics):
                failures.append((path, result))
            for d in diagnostics:
                unique.setdefault((d["path"], d["line"], d["col"], d["check"], d["message"]), d)

    diagnostics = sorted(unique.values(), key=lambda d: (d["path"], d["line"], d["col"]))
    found = version(args.clang_tidy)
    pinned = pinned_version()
    with open(args.output, "w") as out:
        write_report(out, found, pinned, len(units), diagnostics, failures)

    errors = sum(d["level"] == "error" for d in diagnostics)
    print(f"clang-tidy {found}: {len(diagnostics)} diagnostics ({errors} errors), "
          f"report written to {args.output}")
    if pinned and pinned != found:
        print(f"warning: requirements-dev.txt pins clang-tidy {pinned}, so findings may differ")
    if failures:
        print(f"clang-tidy failed on {len(failures)} files, see the report")
        sys.exit(1)


if __name__ == "__main__":
    main()
