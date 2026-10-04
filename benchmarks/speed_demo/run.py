#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Measure the same one-row edit-distance algorithm in L001 and CPython."""

import argparse
import hashlib
import json
import platform
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SOURCE = Path(__file__).with_name("distance.l001")
PYTHON_SOURCE = Path(__file__).with_name("distance.py")


def execute(argv: list[str], timeout: int) -> tuple[subprocess.CompletedProcess[str], float]:
    started = time.perf_counter_ns()
    result = subprocess.run(argv, cwd=ROOT, text=True, capture_output=True, timeout=timeout,
                            check=False)
    seconds = (time.perf_counter_ns() - started) / 1_000_000_000
    if result.returncode:
        raise RuntimeError(f"command failed ({result.returncode}): {argv}\n{result.stderr}")
    return result, seconds


def measured_result(argv: list[str], size: int) -> tuple[int, float]:
    result, seconds = execute([*argv, str(size)], 120)
    if result.stderr or not result.stdout.endswith("\n"):
        raise RuntimeError(f"unexpected program streams from {argv}: {result!r}")
    lines = result.stdout.splitlines()
    if len(lines) != 1 or not lines[0].isascii() or not lines[0].isdecimal():
        raise RuntimeError(f"non-numeric result from {argv}: {result.stdout!r}")
    return int(lines[0]), seconds


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def reference_distance(size: int) -> int:
    left = [(i * 73 + i // 17 + 19) % 251 for i in range(size)]
    right = [(j * 53 + j // 11 + 7) % 251 for j in range(size)]
    table = [list(range(size + 1))]
    for i in range(1, size + 1):
        current = [i]
        for j in range(1, size + 1):
            current.append(min(table[i - 1][j] + 1, current[j - 1] + 1,
                               table[i - 1][j - 1] + (left[i - 1] != right[j - 1])))
        table.append(current)
    return table[size][size]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--size", type=int, default=4200)
    parser.add_argument("--warmup", type=int, default=1)
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--cc", default="gcc")
    parser.add_argument("--compiler", type=Path, help="existing l001c; otherwise build from source")
    parser.add_argument("--output", type=Path, help="new result directory; defaults under build/")
    args = parser.parse_args()
    if not 1 <= args.size <= 10000 or not 0 <= args.warmup <= 5 or not 1 <= args.repeats <= 20:
        parser.error("size must be 1..10000, warmup 0..5, repeats 1..20")

    (ROOT / "build").mkdir(exist_ok=True)
    if args.output:
        output = args.output.resolve()
        output.mkdir(parents=True, exist_ok=False)
    else:
        output = Path(tempfile.mkdtemp(prefix="speed-demo-", dir=ROOT / "build"))
    binary = output / "distance"
    compiler_build_seconds = None
    compiler_build_command = None
    if args.compiler:
        compiler = args.compiler.resolve()
        if not compiler.is_file():
            raise RuntimeError(f"compiler is missing: {compiler}")
    else:
        compiler = output / "l001c"
        compiler_build_command = ["bash", str(ROOT / "tests/build_compiler.sh"), str(compiler)]
        _, compiler_build_seconds = execute(compiler_build_command, 240)

    build_command = [str(compiler), "build", str(SOURCE), "-o", str(binary),
                     "--cc", args.cc, "--release"]
    _, program_build_seconds = execute(build_command, 120)
    l001_command = [str(binary)]
    python_command = [sys.executable, "-B", str(PYTHON_SOURCE)]
    sanity = {}
    for size in (1, 17, 64, 127):
        expected = reference_distance(size)
        for name, command in (("l001", l001_command), ("python", python_command)):
            actual, _ = measured_result(command, size)
            if actual != expected:
                raise RuntimeError(f"{name} failed independent {size}-element oracle: {actual} != {expected}")
        sanity[str(size)] = expected
    l001_answer, _ = measured_result(l001_command, args.size)
    python_answer, _ = measured_result(python_command, args.size)
    if l001_answer != python_answer:
        raise RuntimeError(f"output mismatch: L001={l001_answer}, Python={python_answer}")

    for _ in range(args.warmup):
        for command in (l001_command, python_command):
            answer, _ = measured_result(command, args.size)
            if answer != python_answer:
                raise RuntimeError(f"warmup output mismatch from {command}: {answer}")

    samples: dict[str, list[float]] = {"l001": [], "python": []}
    for repeat in range(args.repeats):
        order = (("l001", l001_command), ("python", python_command))
        if repeat % 2:
            order = tuple(reversed(order))
        for name, command in order:
            answer, seconds = measured_result(command, args.size)
            if answer != python_answer:
                raise RuntimeError(f"measured output mismatch from {name}: {answer}")
            samples[name].append(seconds)

    l001_median = statistics.median(samples["l001"])
    python_median = statistics.median(samples["python"])
    gcc_version = execute([args.cc, "--version"], 10)[0].stdout.splitlines()[0]
    report = {
        "algorithm": "one-row-levenshtein-v1",
        "size": args.size,
        "cells": args.size * args.size,
        "result": python_answer,
        "independent_small_oracle": sanity,
        "warmup": args.warmup,
        "repeats": args.repeats,
        "commands": {
            "compiler_build": compiler_build_command,
            "program_build": build_command,
            "l001_run": [*l001_command, str(args.size)],
            "python_run": [*python_command, str(args.size)],
        },
        "build_seconds": {"compiler": compiler_build_seconds, "l001_program": program_build_seconds},
        "versions": {"python": sys.version.splitlines()[0], "c_backend": gcc_version,
                     "l001c": execute([str(compiler), "version"], 10)[0].stdout.strip()},
        "environment": {"platform": platform.platform(), "processor": platform.processor()},
        "sha256": {"l001_source": digest(SOURCE), "python_source": digest(PYTHON_SOURCE),
                   "l001_compiler": digest(compiler), "l001_binary": digest(binary)},
        "samples_seconds": samples,
        "median_seconds": {"l001": l001_median, "python": python_median},
        "observed_python_over_l001": python_median / l001_median,
        "scope": "single-host raw observation, not a general language speed claim",
    }
    (output / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"edit distance: {python_answer} ({args.size * args.size:,} cells)")
    print(f"L001 median:   {l001_median:.3f} s")
    print(f"Python median: {python_median:.3f} s")
    print(f"Observed ratio (Python/L001): {python_median / l001_median:.2f}x")
    print(f"L001 program build: {program_build_seconds:.3f} s")
    print(f"Raw report: {output / 'report.json'}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
        print(f"speed demo failed: {error}", file=sys.stderr)
        raise SystemExit(1)
