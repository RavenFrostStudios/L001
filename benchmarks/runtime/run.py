#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Deterministic runtime-input harness; measurements are not performance claims."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import signal
import statistics
import subprocess
import sys
import time

from reference import FAMILIES, calculate, canonical, checksum, file_bytes


ROOT = Path(__file__).resolve().parents[2]
OUTPUT_LIMIT = 65536
INPUT_KEYS = {
    "checked_accumulation": {"n", "seed"},
    "packed_traversal": {"count", "passes", "seed"},
    "heapsort": {"n", "seed"},
    "text_concat": {"fragment", "count"},
    "array_growth_clone": {"n", "seed"},
    "file_processing": {"lines", "seed"},
}


def reject_nonfinite(value):
    raise ValueError(f"non-finite JSON number: {value}")


def load_json(path):
    return json.loads(path.read_text(encoding="utf-8"), parse_constant=reject_nonfinite)


def sha256_bytes(value):
    return hashlib.sha256(value).hexdigest()


def project_file(name):
    if not isinstance(name, str):
        raise ValueError("source path must be a string")
    path = Path(name)
    if path.is_absolute() or ".." in path.parts:
        raise ValueError(f"source path must be project-relative: {name}")
    resolved = (ROOT / path).resolve()
    if not resolved.is_relative_to(ROOT) or not resolved.is_file():
        raise ValueError(f"missing or external source: {name}")
    return resolved


def load_cases(path):
    data = load_json(path)
    workloads = data.get("workloads")
    if data.get("version") != 1 or not isinstance(workloads, list) or len(workloads) != 6:
        raise ValueError("runtime manifest must contain six version-1 workloads")
    if any(not isinstance(w, dict) for w in workloads) or {w.get("id") for w in workloads} != FAMILIES:
        raise ValueError("runtime manifest does not cover every Section 25.3 workload")
    cases = []
    for workload in workloads:
        if not isinstance(workload.get("contract"), str) or not workload["contract"]:
            raise ValueError("workload contract missing")
        if not isinstance(workload.get("cases"), list) or not workload["cases"]:
            raise ValueError("workload has no cases")
        for case in workload["cases"]:
            if not isinstance(case, dict):
                raise ValueError("invalid runtime case")
            parameters = case.get("input")
            if not isinstance(parameters, dict) or not isinstance(case.get("id"), str):
                raise ValueError("invalid runtime case")
            if set(parameters) != INPUT_KEYS[workload["id"]]:
                raise ValueError("runtime case input does not match workload contract")
            if (workload["id"] == "text_concat" and
                    (not isinstance(parameters["fragment"], str) or
                     type(parameters["count"]) is not int)):
                raise ValueError("text inputs require a fragment and integer count")
            if (workload["id"] != "text_concat" and
                    any(type(value) is not int for value in parameters.values())):
                raise ValueError("numeric inputs must be integers")
            if any(isinstance(v, int) and (v < 0 or v > 100000) for v in parameters.values()):
                raise ValueError("runtime input outside harness bound")
            if any(isinstance(v, str) and len(v.encode("utf-8")) > 64 for v in parameters.values()):
                raise ValueError("runtime text input exceeds harness bound")
            if (workload["id"] == "text_concat" and
                    (not parameters["fragment"] or
                     len(parameters["fragment"].encode("utf-8")) * parameters["count"] > 16000)):
                raise ValueError("text output exceeds harness bound")
            if workload["id"] == "heapsort" and parameters["n"] > 4096:
                raise ValueError("heapsort output exceeds harness bound")
            cases.append({"id": case["id"], "workload": workload["id"], "input": parameters})
    ids = [case["id"] for case in cases]
    if len(ids) != len(set(ids)) or any(not re.fullmatch(r"[a-z0-9_]+", i) for i in ids):
        raise ValueError("runtime case IDs must be unique identifiers")
    return cases


def load_implementation(path):
    data = load_json(path)
    required = ("name", "language", "algorithm_revision", "flags", "version_argv",
                "build_argv", "run_argv", "source_paths")
    if any(field not in data for field in required):
        raise ValueError("implementation metadata is incomplete")
    if any(not isinstance(data[field], str) or not data[field] for field in required[:3]):
        raise ValueError("implementation identity is incomplete")
    for field in ("flags", "version_argv", "build_argv", "run_argv", "source_paths"):
        if not isinstance(data[field], list) or any(not isinstance(v, str) for v in data[field]):
            raise ValueError(f"implementation {field} must be a string array")
    if not data["version_argv"] or not data["run_argv"] or not data["source_paths"]:
        raise ValueError("version command, run command, and sources are required")
    for source in data["source_paths"]:
        project_file(source)
    return data


def expand(command, output):
    values = {"{python}": sys.executable, "{repo}": str(ROOT),
              "{output}": str(output)}
    return [replace_all(arg, values) for arg in command]


def replace_all(value, replacements):
    for marker, replacement in replacements.items():
        value = value.replace(marker, replacement)
    return value


def invoke(argv, payload, cwd, timeout_ms):
    started = time.monotonic_ns()
    try:
        process = subprocess.Popen(argv, cwd=cwd, stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   start_new_session=True)
        try:
            stdout, stderr = process.communicate(payload, timeout=timeout_ms / 1000)
            timed_out = False
        except subprocess.TimeoutExpired:
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            stdout, stderr = process.communicate()
            timed_out = True
        return {"argv": argv, "exit_code": process.returncode, "timed_out": timed_out,
                "wall_ns": time.monotonic_ns() - started,
                "stdout": stdout[:OUTPUT_LIMIT].decode("utf-8", "replace"),
                "stderr": stderr[:OUTPUT_LIMIT].decode("utf-8", "replace"),
                "output_truncated": len(stdout) > OUTPUT_LIMIT or len(stderr) > OUTPUT_LIMIT}
    except OSError as error:
        return {"argv": argv, "exit_code": None, "timed_out": False,
                "wall_ns": time.monotonic_ns() - started, "stdout": "",
                "stderr": str(error), "output_truncated": False}


def write_json(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, sort_keys=True, indent=2,
                               allow_nan=False) + "\n", encoding="utf-8")


def case_data(case, output, write_fixture):
    parameters = case["input"]
    contents = file_bytes(parameters) if case["workload"] == "file_processing" else None
    fixture_path = output / "fixtures" / f"{case['id']}.txt" if contents is not None else None
    if write_fixture and contents is not None:
        fixture_path.parent.mkdir(parents=True, exist_ok=True)
        fixture_path.write_bytes(contents)
    expected = calculate(case["workload"], parameters, contents)
    payload = {"protocol_version": 1, "case_id": case["id"],
               "workload": case["workload"], "input": parameters,
               "file_path": str(fixture_path) if fixture_path else None}
    return payload, expected, sha256_bytes(contents) if contents is not None else None


def run_sample(case, payload, expected, fixture_hash, phase, iteration, command, output, timeout_ms):
    process = invoke(command, canonical(payload), output, timeout_ms)
    fixture_changed = False
    fixture_after = None
    if fixture_hash is not None:
        try:
            fixture_after = sha256_bytes(Path(payload["file_path"]).read_bytes())
            fixture_changed = fixture_after != fixture_hash
        except OSError:
            fixture_changed = True
    observed = None
    if process["exit_code"] == 0 and not process["timed_out"] and not process["output_truncated"]:
        try:
            parsed = json.loads(process["stdout"], parse_constant=reject_nonfinite)
            if isinstance(parsed, dict) and parsed.get("protocol_version") == 1:
                observed = parsed.get("result")
        except (ValueError, json.JSONDecodeError):
            pass
    matched = not fixture_changed and observed is not None and canonical(observed) == canonical(expected)
    return {"case_id": case["id"], "phase": phase, "iteration": iteration,
            "status": "input_modified" if fixture_changed else "passed" if matched else "mismatch" if observed is not None else
                      "timeout" if process["timed_out"] else "process_error",
            "observed_checksum": checksum(observed) if observed is not None else None,
            "expected_checksum": checksum(expected), "process": process,
            "fixture_sha256_after": fixture_after, "peak_rss_bytes": None}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", type=Path, default=ROOT / "benchmarks/runtime/cases.json")
    parser.add_argument("--implementation", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--case-ids", default="all")
    parser.add_argument("--warmup", type=int, default=1)
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--timeout-ms", type=int, default=10000)
    parser.add_argument("--execute", action="store_true")
    args = parser.parse_args()
    try:
        cases = load_cases(args.manifest)
        by_id = {case["id"]: case for case in cases}
        selected = list(by_id) if args.case_ids == "all" else args.case_ids.split(",")
        if not selected or len(selected) != len(set(selected)) or any(i not in by_id for i in selected):
            raise ValueError("unknown or duplicate case ID")
        if (args.warmup < 0 or args.warmup > 20 or args.repeats < 1 or args.repeats > 100 or
                args.timeout_ms < 1 or args.timeout_ms > 3600000 or
                len(selected) * (args.warmup + args.repeats) > 1000):
            raise ValueError("invalid warmup/repeats/timeout or too many invocations")
        implementation = load_implementation(args.implementation) if args.implementation else None
        if args.execute and implementation is None:
            raise ValueError("--execute requires --implementation")
        if args.output.exists():
            raise ValueError("output directory already exists")
        args.output = args.output.resolve()
        args.output.mkdir(parents=True)
        machine = {"platform": platform.platform(), "machine": platform.machine(),
                   "processor": platform.processor(), "cpu_count": os.cpu_count(),
                   "python_version": platform.python_version(),
                   "memory_method": "unmeasured_harness_validation"}
        parameter_record = {"warmup": args.warmup, "repeats": args.repeats,
                            "timeout_ms": args.timeout_ms, "case_ids": selected}
        report = {"schema_version": 1, "status": "unrun_no_execute",
                  "full_runtime_memory_results": "unrun_separate_gate",
                  "claims": {"performance": [], "memory": []},
                  "manifest_sha256": sha256_bytes(args.manifest.read_bytes()),
                  "environment": machine, "parameters": parameter_record,
                  "implementation": None, "cases": [], "raw_results": "raw.json"}
        raw = {"schema_version": 1, "measurements": []}
        if args.execute:
            source_hashes = {name: sha256_bytes(project_file(name).read_bytes())
                             for name in implementation["source_paths"]}
            build = (invoke(expand(implementation["build_argv"], args.output), b"",
                            args.output, args.timeout_ms) if implementation["build_argv"] else None)
            build_ok = build is None or (build["exit_code"] == 0 and not build["timed_out"] and
                                         not build["output_truncated"])
            version_command = expand(implementation["version_argv"], args.output)
            version = invoke(version_command, b"", args.output, args.timeout_ms) if build_ok else None
            if build_ok and (version["exit_code"] != 0 or version["timed_out"] or
                             version["output_truncated"] or not version["stdout"].strip()):
                raise ValueError("implementation version command failed or returned no version")
            report["implementation"] = {
                "name": implementation["name"], "language": implementation["language"],
                "algorithm_revision": implementation["algorithm_revision"],
                "version": version["stdout"].strip().splitlines()[0] if version else "unavailable_due_to_build_failure",
                "flags": implementation["flags"],
                "source_hashes": source_hashes,
                "version_command": version_command, "run_command": expand(implementation["run_argv"], args.output),
                "build": {"status": "ok" if build and build_ok else "failed" if build else "not_required",
                          "wall_ns": build["wall_ns"] if build else None,
                          "argv": build["argv"] if build else [],
                          "exit_code": build["exit_code"] if build else None,
                          "stdout": build["stdout"] if build else "",
                          "stderr": build["stderr"] if build else ""}}
            report["status"] = "validation_passed" if build_ok else "build_failed"
        for case_id in selected:
            case = by_id[case_id]
            payload, expected, fixture_hash = case_data(case, args.output, args.execute)
            summary = {"case_id": case_id, "workload": case["workload"],
                       "input": case["input"],
                       "input_sha256": checksum(case["input"]),
                       "input_bytes": len(canonical(case["input"])),
                       "fixture_sha256": fixture_hash,
                       "expected_checksum": checksum(expected),
                       "status": "unrun", "warmup_count": 0, "repeat_count": 0,
                       "median_ns_rounded": None, "spread_ns": None}
            if args.execute and report["status"] != "build_failed":
                samples = []
                for phase, count in (("warmup", args.warmup), ("measurement", args.repeats)):
                    for index in range(count):
                        sample = run_sample(case, payload, expected, fixture_hash, phase, index,
                                            report["implementation"]["run_command"],
                                            args.output, args.timeout_ms)
                        raw["measurements"].append(sample)
                        samples.append(sample)
                summary["warmup_count"] = args.warmup
                summary["repeat_count"] = args.repeats
                summary["status"] = "passed" if all(s["status"] == "passed" for s in samples) else "failed"
                if summary["status"] == "failed":
                    report["status"] = "validation_failed"
                else:
                    times = [s["process"]["wall_ns"] for s in samples if s["phase"] == "measurement"]
                    summary["median_ns_rounded"] = round(statistics.median(times))
                    summary["spread_ns"] = max(times) - min(times)
            report["cases"].append(summary)
        write_json(args.output / "raw.json", raw)
        write_json(args.output / "report.json", report)
        print(json.dumps({"status": report["status"], "cases": len(report["cases"]),
                          "full_runtime_memory_results": report["full_runtime_memory_results"]},
                         sort_keys=True))
        return 0 if report["status"] in ("unrun_no_execute", "validation_passed") else 1
    except (ValueError, OSError, KeyError, TypeError, json.JSONDecodeError) as error:
        print(f"runtime harness: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
