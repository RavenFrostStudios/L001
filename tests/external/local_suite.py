#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Run and independently revalidate a complete, unchanged-tree GCC aggregate.

Receipts are local, hash-linked execution evidence, not signed attestations or
clean-checkout/platform evidence. Call validate_receipt(path, root=...) from a
gate; a non-passing, stale, incomplete or inconsistent receipt raises Failure.
"""

import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import signal
import subprocess
import sys
import time

import doc_support
import source_privacy


ROOT = Path(__file__).resolve().parents[2]
EXCLUDED = {"build", "__pycache__", ".l001-cache", ".git"}
INPUT_DIRS = ("compiler", "tests", "schemas", "benchmarks", "examples", "docs", ".github",
              "experiments/seed-compiler")
INPUT_FILES = ("README.md", "RFS_AI_Language_Codex_Astra_Design_v0_1.md", "LICENSE-APACHE",
               "LICENSE-MIT", "NOTICE", ".gitignore")
TOOLS = ("bash", "gcc", "c++", "python3")
COMMAND = ["bash", "tests/all.sh"]
ENVIRONMENT = {"L001_TEST_CC": "gcc", "LC_ALL": "C"}


class Failure(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise Failure(message)


def sha_file(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def snapshot_inputs(root=ROOT):
    """Deterministic relative-path/hash map; generated build/cache trees excluded."""
    root = Path(root).resolve()
    files = set()
    for name in INPUT_DIRS:
        folder = root / name
        if not folder.is_dir():
            continue
        require(not folder.is_symlink(), f"input directory symlink is not snapshot-safe: {folder}")
        for directory, dirs, names in os.walk(folder, followlinks=False):
            dirs[:] = sorted(name for name in dirs if name not in EXCLUDED)
            if Path(directory) == root / "docs":
                # Evidence is output, unlike normative/reference and decision docs.
                dirs[:] = [name for name in dirs if name != "evidence"]
            for name in dirs:
                require(not (Path(directory) / name).is_symlink(),
                        f"input directory symlink is not snapshot-safe: {Path(directory) / name}")
            for name in sorted(names):
                path = Path(directory) / name
                require(not path.is_symlink(), f"input symlink is not snapshot-safe: {path}")
                if path.is_file():
                    files.add(path)
    for path in root.glob("CMake*"):
        require(not path.is_symlink(), f"CMake input symlink is not snapshot-safe: {path}")
        if path.is_file():
            files.add(path)
    for name in INPUT_FILES:
        path = root / name
        require(not path.is_symlink(), f"static input symlink is not snapshot-safe: {path}")
        if path.is_file():
            files.add(path)
    result = {path.relative_to(root).as_posix(): sha_file(path)
              for path in sorted(files)}
    # Link assertions consume these retained files even though other build output
    # is intentionally excluded from source freshness.
    result.update(doc_support.collect(root)["files"])
    identity = root / source_privacy.IDENTITY
    if identity.exists() or identity.is_symlink():
        require(identity.is_file() and not identity.is_symlink(), "invalid source snapshot identity file")
        result[source_privacy.IDENTITY] = sha_file(identity)
    require(any(name.startswith("compiler/") for name in result),
            "compiler inputs are missing")
    require("tests/all.sh" in result, "aggregate script is missing")
    return result


def environment():
    result = {"platform": platform.platform(), "system": platform.system(),
            "machine": platform.machine(), "python": platform.python_version(),
            "variables": dict(ENVIRONMENT), "compiler_override_removed": True}
    if source_privacy.PIN in os.environ:
        result["variables"][source_privacy.PIN] = os.environ[source_privacy.PIN]
    return result


def clean_env():
    # Never inherit a prebuilt compiler, injected failure switch or suite filter.
    result = {key: value for key, value in os.environ.items()
              if not key.startswith("L001_") and key not in ("BASH_ENV", "ENV")}
    result.update(ENVIRONMENT)
    if source_privacy.PIN in os.environ:
        pin = os.environ[source_privacy.PIN]
        require(re.fullmatch(r"[0-9a-f]{64}", pin) is not None, "invalid source snapshot pin")
        result[source_privacy.PIN] = pin
    return result


def probe(argv, root, timeout=20):
    try:
        proc = subprocess.run(argv, cwd=root, env=clean_env(), capture_output=True,
                              timeout=timeout, check=False)
    except (OSError, subprocess.TimeoutExpired) as exc:
        raise Failure(f"probe failed for {argv[0]}: {type(exc).__name__}") from exc
    return {"argv": argv, "exit_status": proc.returncode,
            "stdout": proc.stdout.decode("utf-8", errors="replace"),
            "stderr": proc.stderr.decode("utf-8", errors="replace")}


def tool_versions(root):
    records = {}
    for name in TOOLS:
        path = shutil.which(name)
        require(path is not None, f"required tool missing: {name}")
        result = probe([path, "--version"], root)
        require(result["exit_status"] == 0 and result["stdout"].strip(),
                f"tool version unavailable: {name}")
        records[name] = {"path": path, "sha256": sha_file(path), **result}
    return records


def revision(root):
    if shutil.which("git") is None:
        return {"revision": None, "dirty": None, "available": False}
    rev = probe(["git", "rev-parse", "HEAD"], root)
    status = probe(["git", "status", "--porcelain=v1", "--untracked-files=normal"], root)
    if rev["exit_status"] or status["exit_status"]:
        return {"revision": None, "dirty": None, "available": False}
    value = rev["stdout"].strip()
    require(re.fullmatch(r"[0-9a-f]{40,64}", value) is not None, "invalid Git revision")
    # Do not persist file names or remote/config data; dirty local evidence is valid
    # only as dirty evidence and cannot be upgraded into a clean-checkout claim.
    return {"revision": value, "dirty": bool(status["stdout"]), "available": True}


def load_registry(root=ROOT):
    root = Path(root).resolve()
    # all.sh deliberately has a source-safe main guard. Sourcing collects the
    # actual Bash registry instead of approximating shell syntax with a regexp.
    result = subprocess.run(
        ["bash", "-c", 'source tests/all.sh; printf "%s\\0" "${required_suites[@]}"'],
        cwd=root, env=clean_env(), capture_output=True, timeout=20, check=False)
    require(result.returncode == 0 and not result.stderr,
            "cannot source the explicit suite registry")
    try:
        suites = result.stdout.decode("utf-8").split("\0")
    except UnicodeDecodeError as exc:
        raise Failure("registry is not UTF-8") from exc
    require(suites[-1] == "", "registry output lacks its terminator")
    suites.pop()
    require(suites and len(set(suites)) == len(suites), "empty or duplicate suite registry")
    for name in suites:
        relative = Path(name)
        require(not relative.is_absolute() and ".." not in relative.parts and
                relative.parts and relative.parts[0] == "tests",
                f"suite path escapes tests: {name}")
        path = root / relative
        require(path.is_file() and path.resolve().is_relative_to(root),
                f"required suite missing or outside root: {name}")
    return suites


def parse_aggregate(stdout, suites):
    """Check exact ordered per-suite count/report/timing triplets and one total."""
    if isinstance(stdout, bytes):
        try:
            stdout = stdout.decode("utf-8")
        except UnicodeDecodeError as exc:
            raise Failure("aggregate stdout is not UTF-8") from exc
    lines = stdout.splitlines()
    require([line for line in lines if line.startswith("L001_SUITE_BACKEND=")] ==
            ["L001_SUITE_BACKEND=gcc"], "aggregate did not use exactly one GCC backend")
    counts = []
    reports = []
    durations = []
    totals = []
    pending = None
    for line in lines:
        if line.startswith("L001_CASES="):
            match = re.fullmatch(r"L001_CASES=([1-9][0-9]*)", line)
            require(match is not None and pending is None, "zero, malformed or duplicate case count")
            pending = int(match[1])
            counts.append(pending)
        elif line.startswith("L001_SUITE_DURATION "):
            match = re.fullmatch(r"L001_SUITE_DURATION suite=(\S+) status=passed "
                                 r"elapsed_ms=([0-9]+) clock=(\S+)", line)
            require(match is not None and pending is not None, "missing or failed suite timing")
            durations.append(match[1])
        elif line.startswith("suite passed:"):
            match = re.fullmatch(r"suite passed: (\S+) \(([1-9][0-9]*) cases\)", line)
            require(match is not None and pending == int(match[2]) and
                    len(durations) == len(reports) + 1 and durations[-1] == match[1],
                    "suite/count/timing report mismatch")
            reports.append(match[1])
            pending = None
        elif line.startswith("L001_TOTAL_CASES="):
            match = re.fullmatch(r"L001_TOTAL_CASES=([1-9][0-9]*)", line)
            require(match is not None and pending is None and reports == suites,
                    "malformed or premature aggregate total")
            totals.append(int(match[1]))
    require(pending is None and reports == suites and durations == suites and
            len(counts) == len(suites), "partial, duplicate or reordered suite coverage")
    require(len(totals) == 1 and totals[0] == sum(counts),
            "missing, duplicate or inconsistent aggregate total")
    return {"suites": [{"path": name, "cases": count}
                       for name, count in zip(suites, counts)],
            "suite_count": len(suites), "total_cases": totals[0],
            "complete_aggregate": True, "backend": "gcc"}


def artifact(path):
    return {"path": path.name, "sha256": sha_file(path), "bytes": path.stat().st_size}


def read_artifact(record, directory):
    require(isinstance(record, dict) and isinstance(record.get("path"), str),
            "artifact metadata missing")
    relative = Path(record["path"])
    require(len(relative.parts) == 1 and not relative.is_absolute(), "unsafe artifact path")
    path = directory / relative
    require(path.is_file() and not path.is_symlink(), "required artifact missing")
    require(artifact(path) == record, "artifact hash or length mismatch")
    return path.read_bytes()


def validate_receipt(path, root=None):
    """Return a fully revalidated receipt, or raise Failure/OSError/ValueError."""
    path = Path(path).resolve()
    receipt = json.loads(path.read_text(encoding="utf-8"))
    root = Path(root if root is not None else ROOT).resolve()
    require(receipt.get("version") == 1 and receipt.get("kind") == "l001-full-gcc-suite",
            "unknown local aggregate receipt")
    require(receipt.get("status") == "passed" and receipt.get("root") == str(root),
            "receipt is unpassed or belongs to another project root")
    require(receipt.get("argv") == COMMAND and receipt.get("cwd") == str(root),
            "receipt did not run exact root aggregate command")
    require(type(receipt.get("exit_status")) is int and receipt["exit_status"] == 0 and
            receipt.get("timed_out") is False and
            type(receipt.get("timeout_seconds")) is int and
            1 <= receipt["timeout_seconds"] <= 7200,
            "aggregate failed, timed out or lacks bounded execution metadata")
    require(type(receipt.get("elapsed_ns")) is int and receipt["elapsed_ns"] > 0,
            "elapsed execution measurement missing")
    require(receipt.get("environment") == environment(), "aggregate environment changed")
    require(receipt.get("tools") == tool_versions(root), "aggregate tool versions or binaries changed")
    current_revision = revision(root)
    require(receipt.get("git_before") == receipt.get("git_after") == current_revision,
            "Git revision or dirty state changed")
    current = snapshot_inputs(root)
    require(receipt.get("inputs_before") == receipt.get("inputs_after") == current,
            "aggregate source/test inputs changed")
    suites = load_registry(root)
    require(receipt.get("registry") == suites, "suite registry changed")
    stdout = read_artifact(receipt.get("stdout"), path.parent)
    read_artifact(receipt.get("stderr"), path.parent)
    require(receipt.get("coverage") == parse_aggregate(stdout, suites),
            "coverage summary disagrees with raw aggregate log")
    return receipt


def run(output, root=ROOT, timeout=7200):
    root = Path(root).resolve()
    output = Path(output).resolve()
    require(type(timeout) is int and 1 <= timeout <= 7200, "timeout must be 1..7200 seconds")
    require(not output.exists(), "output directory already exists; preserve original evidence")
    require(not output.is_relative_to(root / "tests") and
            not output.is_relative_to(root / "compiler"), "output overlaps source inputs")
    output.mkdir(parents=True, exist_ok=False)
    receipt_path = output / "receipt.json"
    receipt = {"version": 1, "kind": "l001-full-gcc-suite", "status": "failed",
               "root": str(root), "cwd": str(root), "argv": list(COMMAND),
               "timeout_seconds": timeout, "environment": environment(),
               "started_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
               "timed_out": False, "exit_status": None}
    try:
        receipt["inputs_before"] = snapshot_inputs(root)
        receipt["registry"] = load_registry(root)
        receipt["tools"] = tool_versions(root)
        receipt["git_before"] = revision(root)
        started = time.monotonic_ns()
        with (output / "stdout.log").open("wb") as stdout, \
             (output / "stderr.log").open("wb") as stderr:
            proc = subprocess.Popen(COMMAND, cwd=root, env=clean_env(), stdout=stdout,
                                    stderr=stderr, start_new_session=True)
            try:
                receipt["exit_status"] = proc.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                receipt["timed_out"] = True
                os.killpg(proc.pid, signal.SIGKILL)
                receipt["exit_status"] = proc.wait()
            except KeyboardInterrupt:
                os.killpg(proc.pid, signal.SIGKILL)
                receipt["exit_status"] = proc.wait()
                raise
            finally:
                receipt["elapsed_ns"] = time.monotonic_ns() - started
                stdout.flush()
                stderr.flush()
                os.fsync(stdout.fileno())
                os.fsync(stderr.fileno())
        receipt["stdout"] = artifact(output / "stdout.log")
        receipt["stderr"] = artifact(output / "stderr.log")
        receipt["inputs_after"] = snapshot_inputs(root)
        receipt["git_after"] = revision(root)
        require(receipt["inputs_before"] == receipt["inputs_after"], "aggregate inputs changed during run")
        require(receipt["git_before"] == receipt["git_after"], "Git state changed during run")
        require(receipt["exit_status"] == 0 and not receipt["timed_out"],
                "aggregate command failed or timed out")
        receipt["coverage"] = parse_aggregate((output / "stdout.log").read_bytes(),
                                              receipt["registry"])
        receipt["status"] = "passed"
    except (Failure, OSError, subprocess.SubprocessError, ValueError) as exc:
        receipt["status"] = "failed"
        receipt["error"] = str(exc)
    finally:
        receipt_path.write_text(json.dumps(receipt, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    if receipt["status"] == "passed":
        validate_receipt(receipt_path, root=root)
    return receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    runner = sub.add_parser("run")
    runner.add_argument("--output", required=True, type=Path)
    runner.add_argument("--root", type=Path, default=ROOT)
    runner.add_argument("--timeout", type=int, default=7200)
    validator = sub.add_parser("validate")
    validator.add_argument("--receipt", type=Path, required=True)
    validator.add_argument("--root", type=Path, default=ROOT)
    args = parser.parse_args()
    try:
        if args.command == "run":
            result = run(args.output, args.root, args.timeout)
            require(result["status"] == "passed", result.get("error", "aggregate failed"))
        else:
            result = validate_receipt(args.receipt, root=args.root)
        print("L001_FULL_GCC_SUITE=passed")
        print(f"L001_FULL_GCC_SUITE_SUITES={result['coverage']['suite_count']}")
        print(f"L001_FULL_GCC_SUITE_CASES={result['coverage']['total_cases']}")
        return 0
    except (Failure, OSError, subprocess.SubprocessError, ValueError) as exc:
        print(f"L001_FULL_GCC_SUITE=failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
