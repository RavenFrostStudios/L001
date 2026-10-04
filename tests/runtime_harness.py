#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline counted protocol/schema smoke, not a runtime benchmark."""

import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "benchmarks/runtime"))
from reference import calculate, file_bytes

RUNNER = ROOT / "benchmarks/runtime/run.py"
SPEC = ROOT / "benchmarks/runtime/fake-implementation.json"
REPORT_SCHEMA = ROOT / "schemas/runtime-benchmark-v1.json"
RAW_SCHEMA = ROOT / "schemas/runtime-raw-v1.json"
VALIDATOR = ROOT / "tests/validate_diagnostics.py"
TINY = "accum_tiny,packed_tiny,heap_tiny,text_tiny,growth_tiny,file_tiny"


def call(arguments, environment=None):
    return subprocess.run(arguments, cwd=ROOT, env=environment, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=45)


def validate(schema, path, expected=0):
    result = call([sys.executable, str(VALIDATOR), str(schema), str(path)])
    assert (result.returncode == 0) == (expected == 0), result.stderr


def main():
    manifest = json.loads((ROOT / "benchmarks/runtime/cases.json").read_text())
    assert len(manifest["workloads"]) == 6
    assert sum(len(workload["cases"]) for workload in manifest["workloads"]) == 13
    assert calculate("checked_accumulation", {"n": 9, "seed": 7}) == {"sum": 60, "count": 9}
    assert calculate("packed_traversal", {"count": 5, "passes": 3, "seed": 2}) == {
        "sum": 75, "weighted": 325, "last": 35}
    assert calculate("heapsort", {"n": 17, "seed": 3})["values"] == [
        -49, -43, -37, -32, -26, -21, -15, -9, -4, 2, 7, 13, 19, 24, 30, 41, 47]
    assert calculate("text_concat", {"fragment": "é\0", "count": 4}) == {
        "byte_len": 16, "bytes_hex": "65cc810065cc810065cc810065cc8100"}
    assert calculate("array_growth_clone", {"n": 8, "seed": 5}) == {
        "original_sum": 1110, "clone_sum": 41, "clone_len": 8, "original_last": -78}
    file_input = {"lines": 6, "seed": 11}
    assert calculate("file_processing", file_input, file_bytes(file_input)) == {
        "lines": 6, "sum": -1743, "weighted": -5173}
    with tempfile.TemporaryDirectory(prefix="l001-runtime-smoke-") as directory:
        base = Path(directory)
        plan = call([sys.executable, str(RUNNER), "--output", str(base / "plan")])
        assert plan.returncode == 0, plan.stderr
        plan_report = json.loads((base / "plan/report.json").read_text())
        plan_raw = json.loads((base / "plan/raw.json").read_text())
        assert plan_report["status"] == "unrun_no_execute"
        assert plan_report["implementation"] is None
        assert len(plan_report["cases"]) == 13
        assert all(case["status"] == "unrun" for case in plan_report["cases"])
        assert plan_raw["measurements"] == []
        validate(REPORT_SCHEMA, base / "plan/report.json")
        validate(RAW_SCHEMA, base / "plan/raw.json")

        smoke = call([sys.executable, str(RUNNER), "--output", str(base / "smoke"),
                      "--implementation", str(SPEC), "--execute", "--case-ids", TINY,
                      "--warmup", "1", "--repeats", "2"])
        assert smoke.returncode == 0, smoke.stderr
        report = json.loads((base / "smoke/report.json").read_text())
        raw = json.loads((base / "smoke/raw.json").read_text())
        validate(REPORT_SCHEMA, base / "smoke/report.json")
        validate(RAW_SCHEMA, base / "smoke/raw.json")
        assert report["status"] == "validation_passed"
        assert report["full_runtime_memory_results"] == "unrun_separate_gate"
        assert report["claims"] == {"performance": [], "memory": []}
        assert report["environment"]["memory_method"] == "unmeasured_harness_validation"
        assert report["implementation"]["version"] == "l001-runtime-fake 1"
        assert report["implementation"]["flags"] == ["-B"]
        assert len(report["implementation"]["source_hashes"]) == 2
        assert all(len(value) == 64 for value in report["implementation"]["source_hashes"].values())
        assert report["implementation"]["build"]["status"] == "ok"
        assert report["implementation"]["build"]["wall_ns"] > 0
        assert report["parameters"]["warmup"] == 1
        assert report["parameters"]["repeats"] == 2
        assert len(report["cases"]) == 6
        assert all(item["status"] == "passed" and item["warmup_count"] == 1 and
                   item["repeat_count"] == 2 and item["median_ns_rounded"] > 0 and
                   item["spread_ns"] >= 0 for item in report["cases"])
        assert report["raw_results"] == "raw.json"
        assert "measurements" not in report
        assert len(raw["measurements"]) == 18
        assert sum(item["phase"] == "warmup" for item in raw["measurements"]) == 6
        assert sum(item["phase"] == "measurement" for item in raw["measurements"]) == 12
        assert all(item["status"] == "passed" and item["peak_rss_bytes"] is None and
                   item["observed_checksum"] == item["expected_checksum"]
                   for item in raw["measurements"])
        fixture = base / "smoke/fixtures/file_tiny.txt"
        assert fixture.is_file()
        file_case = next(item for item in report["cases"] if item["case_id"] == "file_tiny")
        assert file_case["input"] == {"lines": 6, "seed": 11}
        assert file_case["fixture_sha256"] == hashlib.sha256(fixture.read_bytes()).hexdigest()

        corrupt_env = os.environ.copy()
        corrupt_env["L001_RUNTIME_FAKE_CORRUPT"] = "text_tiny"
        corrupt = call([sys.executable, str(RUNNER), "--output", str(base / "corrupt"),
                        "--implementation", str(SPEC), "--execute", "--case-ids", "text_tiny",
                        "--warmup", "0", "--repeats", "2"], corrupt_env)
        assert corrupt.returncode == 1, corrupt.stderr
        corrupt_report = json.loads((base / "corrupt/report.json").read_text())
        corrupt_raw = json.loads((base / "corrupt/raw.json").read_text())
        validate(REPORT_SCHEMA, base / "corrupt/report.json")
        validate(RAW_SCHEMA, base / "corrupt/raw.json")
        assert corrupt_report["status"] == "validation_failed"
        assert corrupt_report["cases"][0]["status"] == "failed"
        assert corrupt_report["cases"][0]["median_ns_rounded"] is None
        assert len(corrupt_raw["measurements"]) == 2
        assert all(item["status"] == "mismatch" and
                   item["observed_checksum"] != item["expected_checksum"]
                   for item in corrupt_raw["measurements"])

        mutate_env = os.environ.copy()
        mutate_env["L001_RUNTIME_FAKE_MUTATE"] = "file_tiny"
        mutated = call([sys.executable, str(RUNNER), "--output", str(base / "mutated"),
                        "--implementation", str(SPEC), "--execute", "--case-ids", "file_tiny",
                        "--warmup", "0", "--repeats", "1"], mutate_env)
        assert mutated.returncode == 1, mutated.stderr
        mutated_report = json.loads((base / "mutated/report.json").read_text())
        mutated_raw = json.loads((base / "mutated/raw.json").read_text())
        validate(REPORT_SCHEMA, base / "mutated/report.json")
        validate(RAW_SCHEMA, base / "mutated/raw.json")
        assert mutated_report["status"] == "validation_failed"
        assert mutated_raw["measurements"][0]["status"] == "input_modified"
        assert mutated_raw["measurements"][0]["observed_checksum"] == \
               mutated_raw["measurements"][0]["expected_checksum"]
        assert mutated_raw["measurements"][0]["fixture_sha256_after"] != \
               mutated_report["cases"][0]["fixture_sha256"]

        build_env = os.environ.copy()
        build_env["L001_RUNTIME_FAKE_BUILD_FAIL"] = "1"
        build_failed = call([sys.executable, str(RUNNER), "--output", str(base / "build-failed"),
                             "--implementation", str(SPEC), "--execute", "--case-ids", "accum_tiny"],
                            build_env)
        assert build_failed.returncode == 1, build_failed.stderr
        build_report = json.loads((base / "build-failed/report.json").read_text())
        build_raw = json.loads((base / "build-failed/raw.json").read_text())
        validate(REPORT_SCHEMA, base / "build-failed/report.json")
        validate(RAW_SCHEMA, base / "build-failed/raw.json")
        assert build_report["status"] == "build_failed"
        assert build_report["implementation"]["build"]["exit_code"] == 7
        assert build_report["implementation"]["build"]["wall_ns"] > 0
        assert build_report["implementation"]["version"] == "unavailable_due_to_build_failure"
        assert build_report["cases"][0]["status"] == "unrun"
        assert build_raw["measurements"] == []

        slow_env = os.environ.copy()
        slow_env["L001_RUNTIME_FAKE_SLEEP"] = "accum_tiny"
        timed = call([sys.executable, str(RUNNER), "--output", str(base / "timed"),
                      "--implementation", str(SPEC), "--execute", "--case-ids", "accum_tiny",
                      "--warmup", "0", "--repeats", "1", "--timeout-ms", "1000"], slow_env)
        assert timed.returncode == 1, timed.stderr
        timed_report = json.loads((base / "timed/report.json").read_text())
        timed_raw = json.loads((base / "timed/raw.json").read_text())
        validate(REPORT_SCHEMA, base / "timed/report.json")
        validate(RAW_SCHEMA, base / "timed/raw.json")
        assert timed_report["status"] == "validation_failed"
        assert timed_raw["measurements"][0]["status"] == "timeout"
        assert timed_raw["measurements"][0]["process"]["timed_out"]

        incomplete = json.loads(SPEC.read_text())
        del incomplete["flags"]
        bad_spec = base / "missing-flags.json"
        bad_spec.write_text(json.dumps(incomplete))
        missing = call([sys.executable, str(RUNNER), "--output", str(base / "missing"),
                        "--implementation", str(bad_spec), "--execute", "--case-ids", "accum_tiny"])
        assert missing.returncode == 2 and "metadata is incomplete" in missing.stderr
        assert not (base / "missing").exists()

        missing_version = json.loads((base / "smoke/report.json").read_text())
        del missing_version["implementation"]["version"]
        bad_report = base / "missing-version.json"
        bad_report.write_text(json.dumps(missing_version))
        validate(REPORT_SCHEMA, bad_report, expected=1)
        missing_wall = json.loads((base / "smoke/raw.json").read_text())
        del missing_wall["measurements"][0]["process"]["wall_ns"]
        bad_raw = base / "missing-wall.json"
        bad_raw.write_text(json.dumps(missing_wall))
        validate(RAW_SCHEMA, bad_raw, expected=1)

    print("RUNTIME_HARNESS=6_families,18_samples,2_corrupt_rejections,input_mutation_rejected,build_failure_retained,timeout_retained,metadata_schema_rejections")
    print("RUNTIME_MEMORY_GATE=unrun")
    print("L001_CASES=32")


if __name__ == "__main__":
    main()
