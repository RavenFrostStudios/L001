#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted schema and fault-injection checks for fair app measurement contracts (l001-p09-app-measurement-contract)."""

import copy
import hashlib
import json
from pathlib import Path
import platform
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
APP_CMP = ROOT / "benchmarks/app_comparison"
sys.path.insert(0, str(APP_CMP))

from measurement_validator import (  # noqa: E402
    MeasurementValidationError,
    validate_plan,
    validate_report,
)

PLAN_PATH = APP_CMP / "measurement_plan-v1.json"
CORPUS_PATH = APP_CMP / "differential_corpus-v1.json"
REF_CLI_PATH = APP_CMP / "asset_audit_reference.py"


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def make_valid_fixture_report(dummy_bin: Path) -> dict:
    stdout_hash = hashlib.sha256(b"L001-ASSET-REPORT\t1\n0\tok\t0\t14695981039346656037\nend\t1\t0\n").hexdigest()
    compiler_hash = hashlib.sha256(b"fixture-compiler-sentinel").hexdigest()
    return {
        "version": 1,
        "kind": "app-measurement-report",
        "evidenceClass": "fixture_smoke_only",
        "realBenchmarkQualified": False,
        "planPath": "benchmarks/app_comparison/measurement_plan-v1.json",
        "planSha256": sha256_file(PLAN_PATH),
        "corpusSha256": sha256_file(CORPUS_PATH),
        "orderSeed": 20261120,
        "orderPolicy": "alternating_seeded",
        "host": {
            "system": platform.system(),
            "machine": platform.machine(),
            "platform": platform.platform(),
            "cpuCount": 4,
        },
        "toolchains": {
            "l001CompilerVersion": "l001c 0.1.0-m1 (fixture)",
            "l001CompilerSha256": compiler_hash,
            "cBackend": "gcc",
            "pythonVersion": platform.python_version(),
        },
        "buildArtifacts": {
            "l001ReleaseBinarySha256": sha256_file(dummy_bin),
            "pythonReferenceSha256": sha256_file(REF_CLI_PATH),
        },
        "setupBuildSeparation": {
            "setupMs": 12,
            "l001BuildMs": 450,
            "includedInExecutionTiming": False,
        },
        "memoryTelemetry": {
            "rssMethod": "ru_maxrss_or_gnu_time_max_rss_kb",
            "allocationMethod": "unmeasured_allocator_counter_null",
            "rssDistinguishedFromAllocations": True,
        },
        "samples": [
            {
                "scenarioId": "single_empty",
                "candidate": "l001_release",
                "phase": "warmup",
                "runOrderIndex": 0,
                "argv": ["empty.bin"],
                "exitStatus": 0,
                "outputValidatedByOracle": True,
                "stdoutSha256": stdout_hash,
                "startupMs": 1,
                "executionMs": 2,
                "maxRssKb": 1024,
                "allocationCount": None,
            },
            {
                "scenarioId": "single_empty",
                "candidate": "python_ref",
                "phase": "warmup",
                "runOrderIndex": 1,
                "argv": ["empty.bin"],
                "exitStatus": 0,
                "outputValidatedByOracle": True,
                "stdoutSha256": stdout_hash,
                "startupMs": 15,
                "executionMs": 5,
                "maxRssKb": 12000,
                "allocationCount": None,
            },
            {
                "scenarioId": "single_empty",
                "candidate": "l001_release",
                "phase": "measured",
                "runOrderIndex": 2,
                "argv": ["empty.bin"],
                "exitStatus": 0,
                "outputValidatedByOracle": True,
                "stdoutSha256": stdout_hash,
                "startupMs": 1,
                "executionMs": 1,
                "maxRssKb": 1024,
                "allocationCount": None,
            },
            {
                "scenarioId": "single_empty",
                "candidate": "python_ref",
                "phase": "measured",
                "runOrderIndex": 3,
                "argv": ["empty.bin"],
                "exitStatus": 0,
                "outputValidatedByOracle": True,
                "stdoutSha256": stdout_hash,
                "startupMs": 14,
                "executionMs": 4,
                "maxRssKb": 12000,
                "allocationCount": None,
            },
        ],
        "unmeasuredMetrics": ["allocationCount"],
        "scopeNote": "Synthetic fixture smoke record only; full application performance remains unrun pending B-APP.",
    }


def main():
    if not __debug__:
        raise SystemExit("app_measurement_contract checks require assertions; Python -O is not permitted")

    cases = 0

    # 1. Validate checked-in fair measurement plan
    plan = validate_plan(PLAN_PATH)
    assert plan["externalVerifierRegistered"] is False
    assert plan["executionProtocol"]["oracleValidationBeforeTiming"] is True
    assert plan["timingBuckets"]["setupSeparate"] is True
    assert plan["timingBuckets"]["buildSeparate"] is True
    cases += 1

    # Confirm the separate fixed six-family runtime manifest remains intact
    runtime_cases = json.loads((ROOT / "benchmarks/runtime/cases.json").read_text(encoding="utf-8"))
    assert runtime_cases["version"] == 1 and len(runtime_cases["workloads"]) == 6
    cases += 1

    with tempfile.TemporaryDirectory(prefix="l001-p09-meas-") as tmp_str:
        tmp = Path(tmp_str)
        dummy_bin = tmp / "asset_audit_fixture_bin"
        dummy_bin.write_bytes(b"fixture-binary-bytes-for-hash-binding")

        # 2. Valid fixture-only smoke report accepted strictly as fixture evidence (realBenchmarkQualified=False)
        valid_report = make_valid_fixture_report(dummy_bin)
        valid_path = tmp / "valid_fixture_report.json"
        valid_path.write_text(json.dumps(valid_report, indent=2), encoding="utf-8")
        verdict = validate_report(
            valid_path,
            expected_artifacts={"l001ReleaseBinarySha256": dummy_bin},
        )
        assert verdict["valid"] is True
        assert verdict["evidenceClass"] == "fixture_smoke_only"
        assert verdict["realBenchmarkQualified"] is False
        assert verdict["sampleCount"] == 4
        cases += 1

        # 3. Valid explicitly unrun report accepted with sampleCount=0 and realBenchmarkQualified=False
        unrun_report = copy.deepcopy(valid_report)
        unrun_report["evidenceClass"] = "unrun"
        unrun_report["samples"] = []
        unrun_report["setupBuildSeparation"]["setupMs"] = None
        unrun_report["setupBuildSeparation"]["l001BuildMs"] = None
        unrun_path = tmp / "valid_unrun_report.json"
        unrun_path.write_text(json.dumps(unrun_report, indent=2), encoding="utf-8")
        unrun_verdict = validate_report(unrun_path)
        assert unrun_verdict["valid"] is True and unrun_verdict["realBenchmarkQualified"] is False
        assert unrun_verdict["sampleCount"] == 0
        cases += 1

        def reject_mutated(label: str, mutator, *, expected_artifacts=None):
            nonlocal cases
            doc = copy.deepcopy(valid_report)
            mutator(doc)
            out = tmp / f"bad_{label}.json"
            out.write_text(json.dumps(doc), encoding="utf-8")
            try:
                validate_report(out, expected_artifacts=expected_artifacts)
            except MeasurementValidationError:
                cases += 1
            else:
                raise AssertionError(f"measurement validator unexpectedly accepted fault: {label}")

        # Fault 1: fake real-measurement evidenceClass claim
        reject_mutated("fake_real_class", lambda d: d.__setitem__("evidenceClass", "real_measurement"))

        # Fault 2: fake realBenchmarkQualified=true
        reject_mutated("fake_real_qualified", lambda d: d.__setitem__("realBenchmarkQualified", True))

        # Fault 3: setup/build timing folded into execution
        reject_mutated(
            "mixed_setup_build",
            lambda d: d["setupBuildSeparation"].__setitem__("includedInExecutionTiming", True),
        )

        # Fault 4: mismatched output hash between L001 and Python candidates
        reject_mutated(
            "mismatched_output_hash",
            lambda d: d["samples"][3].__setitem__("stdoutSha256", "0" * 64),
        )

        # Fault 5: unequal work (different argv between candidates)
        reject_mutated(
            "unequal_argv",
            lambda d: d["samples"][3].__setitem__("argv", ["empty.bin", "extra.bin"]),
        )

        # Fault 6: sample without oracle validation
        reject_mutated(
            "unvalidated_oracle",
            lambda d: d["samples"][2].__setitem__("outputValidatedByOracle", False),
        )

        # Fault 7: missing warmup or measured phase
        reject_mutated(
            "missing_measured_phase",
            lambda d: d.__setitem__("samples", d["samples"][:2]),
        )

        # Fault 8: missing paired candidate
        reject_mutated(
            "missing_candidate",
            lambda d: d.__setitem__("samples", [d["samples"][0], d["samples"][2]]),
        )

        # Fault 9: non-contiguous runOrderIndex
        reject_mutated(
            "non_contiguous_order",
            lambda d: d["samples"][2].__setitem__("runOrderIndex", 99),
        )

        # Fault 10: missing host metadata
        reject_mutated("missing_host", lambda d: d.pop("host"))

        # Fault 11: tampered planSha256
        reject_mutated("tampered_plan_hash", lambda d: d.__setitem__("planSha256", "a" * 64))

        # Fault 12: tampered corpusSha256
        reject_mutated("tampered_corpus_hash", lambda d: d.__setitem__("corpusSha256", "b" * 64))

        # Fault 13: missing referenced artifact on disk
        reject_mutated(
            "missing_artifact_file",
            lambda d: None,
            expected_artifacts={"l001ReleaseBinarySha256": tmp / "does-not-exist.bin"},
        )

        # Fault 14: fabricated value for metric explicitly listed in unmeasuredMetrics
        reject_mutated(
            "fabricated_unmeasured_metric",
            lambda d: d["samples"][2].__setitem__("allocationCount", 42),
        )

        # Fault 15: negative execution timing
        reject_mutated(
            "negative_timing",
            lambda d: d["samples"][2].__setitem__("executionMs", -1),
        )

    assert cases > 0
    print(f"App measurement contract: plan, fixture-only/unrun reports and fault rejections passed")
    print(f"L001_CASES={cases}")


if __name__ == "__main__":
    main()
