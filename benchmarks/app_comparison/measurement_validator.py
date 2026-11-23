#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Strict validator for Python-role application measurement plans and reports.

Accepts valid fixture-only smoke records strictly as fixture evidence
(`realBenchmarkQualified: false`). Rejects mismatched outputs/work, missing
metadata/samples/artifacts, fake real-run claims, setup/build time folded into
execution, and non-monotonic/unvalidated samples.
"""

import hashlib
import json
from pathlib import Path
import subprocess
import sys
from typing import Optional

ROOT = Path(__file__).resolve().parents[2]
DIR = Path(__file__).resolve().parent
PLAN_SCHEMA = DIR / "schemas/app-measurement-plan-v1.json"
REPORT_SCHEMA = DIR / "schemas/app-measurement-report-v1.json"


class MeasurementValidationError(ValueError):
    """Raised when a measurement plan or report fails structural or semantic checks."""


def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def _schema_check(schema_path: Path, doc_path: Path) -> None:
    proc = subprocess.run(
        [sys.executable, str(ROOT / "tests/validate_diagnostics.py"), str(schema_path), str(doc_path)],
        capture_output=True,
        text=True,
        timeout=15,
    )
    if proc.returncode != 0:
        raise MeasurementValidationError(f"schema validation failed for {doc_path.name}: {proc.stderr.strip()}")


def validate_plan(plan_path: Path, *, root: Path = ROOT) -> dict:
    if not plan_path.is_file():
        raise MeasurementValidationError(f"measurement plan missing: {plan_path}")
    _schema_check(PLAN_SCHEMA, plan_path)
    plan = json.loads(plan_path.read_text(encoding="utf-8"))

    for key in ("corpusPath", "contractPath", "referenceCliPath"):
        target = (root / plan[key]).resolve()
        if not target.is_relative_to(root.resolve()) or not target.is_file():
            raise MeasurementValidationError(f"referenced plan artifact missing: {key}={plan[key]!r}")

    if plan["externalVerifierRegistered"] is not False:
        raise MeasurementValidationError("B-APP external verifier is not registered; plan cannot claim registered")

    candidates = plan["executionProtocol"]["candidates"]
    if set(candidates) != {"l001_release", "python_ref"} or len(candidates) != 2:
        raise MeasurementValidationError(f"plan candidates must be exactly l001_release and python_ref: {candidates}")
    if not plan["interpretationLimits"]:
        raise MeasurementValidationError("plan must declare explicit interpretationLimits")
    return plan


def validate_report(
    report_path: Path,
    *,
    plan_path: Optional[Path] = None,
    root: Path = ROOT,
    expected_artifacts: Optional[dict[str, Path]] = None,
) -> dict:
    if not report_path.is_file():
        raise MeasurementValidationError(f"measurement report missing: {report_path}")

    raw = json.loads(report_path.read_text(encoding="utf-8"))
    # Explicit semantic rejection before schema check for clearer error reporting on fake real-run claims.
    if raw.get("evidenceClass") not in ("fixture_smoke_only", "unrun"):
        raise MeasurementValidationError(
            f"fake or unauthorized real-measurement evidenceClass rejected: {raw.get('evidenceClass')!r}"
        )
    if raw.get("realBenchmarkQualified") is not False:
        raise MeasurementValidationError("fixture validator cannot qualify realBenchmarkQualified=true")

    _schema_check(REPORT_SCHEMA, report_path)

    resolved_plan_path = plan_path or (root / raw["planPath"]).resolve()
    plan = validate_plan(resolved_plan_path, root=root)
    if raw["planSha256"] != _sha256_file(resolved_plan_path):
        raise MeasurementValidationError("report planSha256 does not match the referenced measurement plan")

    corpus_path = (root / plan["corpusPath"]).resolve()
    if raw["corpusSha256"] != _sha256_file(corpus_path):
        raise MeasurementValidationError("report corpusSha256 does not match the differential corpus")

    ref_cli_path = (root / plan["referenceCliPath"]).resolve()
    if raw["buildArtifacts"]["pythonReferenceSha256"] != _sha256_file(ref_cli_path):
        raise MeasurementValidationError("report pythonReferenceSha256 does not match reference CLI bytes")

    if expected_artifacts:
        for key, artifact_path in expected_artifacts.items():
            if not artifact_path.is_file():
                raise MeasurementValidationError(f"missing expected artifact file for {key}: {artifact_path}")
            if raw["buildArtifacts"].get(key) != _sha256_file(artifact_path):
                raise MeasurementValidationError(f"artifact hash mismatch for {key}")

    if raw["setupBuildSeparation"]["includedInExecutionTiming"] is not False:
        raise MeasurementValidationError("setup/build timing must never be folded into execution timing")

    if raw["orderPolicy"] != plan["executionProtocol"]["orderPolicy"]:
        raise MeasurementValidationError("report orderPolicy differs from measurement plan")
    if raw["orderSeed"] != plan["executionProtocol"]["seed"]:
        raise MeasurementValidationError("report orderSeed differs from measurement plan")

    samples = raw["samples"]
    if raw["evidenceClass"] == "unrun":
        if samples:
            raise MeasurementValidationError("unrun report must not contain timing samples")
        return {
            "valid": True,
            "evidenceClass": "unrun",
            "realBenchmarkQualified": False,
            "sampleCount": 0,
        }

    # fixture_smoke_only checks
    if not samples:
        raise MeasurementValidationError("fixture_smoke_only report must include paired smoke samples")

    # Verify strict sequential runOrderIndex 0..len-1
    order_indices = [s["runOrderIndex"] for s in samples]
    if order_indices != list(range(len(samples))):
        raise MeasurementValidationError(f"runOrderIndex must be contiguous 0..N-1, got {order_indices}")

    # Group by scenarioId and ensure both candidates executed identical work & produced matching outputs.
    by_scenario: dict[str, dict[str, list[dict]]] = {}
    for sample in samples:
        if sample["outputValidatedByOracle"] is not True:
            raise MeasurementValidationError("every sample must pass independent oracle validation before comparison")
        if sample["phase"] == "measured" and sample["executionMs"] is None:
            raise MeasurementValidationError("measured smoke sample missing executionMs (keep unmeasured metrics in unmeasuredMetrics)")
        # If memory allocation count is declared unmeasured, it must stay null.
        if "allocationCount" in raw["unmeasuredMetrics"] and sample["allocationCount"] is not None:
            raise MeasurementValidationError("metric listed as unmeasured cannot carry a fabricated numeric value")
        by_scenario.setdefault(sample["scenarioId"], {}).setdefault(sample["candidate"], []).append(sample)

    for scenario_id, per_candidate in by_scenario.items():
        if set(per_candidate) != {"l001_release", "python_ref"}:
            raise MeasurementValidationError(
                f"scenario {scenario_id!r} missing paired candidate; found {sorted(per_candidate)}"
            )
        l001_runs = per_candidate["l001_release"]
        py_runs = per_candidate["python_ref"]

        # Must have both warmup and measured phases represented for each candidate.
        for cand, runs in (("l001_release", l001_runs), ("python_ref", py_runs)):
            phases = {r["phase"] for r in runs}
            if not {"warmup", "measured"} <= phases:
                raise MeasurementValidationError(
                    f"scenario {scenario_id!r} candidate {cand} missing warmup or measured phase: {sorted(phases)}"
                )

        # Identical argv, exit status, and oracle-validated stdout hash across both candidates.
        ref_argv = l001_runs[0]["argv"]
        ref_status = l001_runs[0]["exitStatus"]
        ref_stdout_hash = l001_runs[0]["stdoutSha256"]
        for run in l001_runs + py_runs:
            if run["argv"] != ref_argv:
                raise MeasurementValidationError(f"scenario {scenario_id!r}: candidate argv mismatch (unequal work)")
            if run["exitStatus"] != ref_status:
                raise MeasurementValidationError(f"scenario {scenario_id!r}: candidate exit status mismatch")
            if run["stdoutSha256"] != ref_stdout_hash:
                raise MeasurementValidationError(
                    f"scenario {scenario_id!r}: candidate stdoutSha256 mismatch (unequal output)"
                )

    return {
        "valid": True,
        "evidenceClass": "fixture_smoke_only",
        "realBenchmarkQualified": False,
        "scenarioCount": len(by_scenario),
        "sampleCount": len(samples),
    }
