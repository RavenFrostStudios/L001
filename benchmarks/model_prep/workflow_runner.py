#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Bounded fixture-only model workflow orchestration runner (l001-p10-workflow-fixture-runner).

Executes the 8 required stages in strict order using argv arrays (never shell=True),
enforces per-stage wall-time timeouts and bounded log capture with truncation
detection, links upstream artifact SHA-256 hashes across stages, tracks setup and
reference costs separately, and validates final evidence via evidence_validator.py.

Real-backend execution fails closed until Category-C decisions (C01-C04), approved
native resource APIs, dependency lock, and an independently registered B-MODEL-CPU
numerical verifier exist.
"""

import hashlib
import json
from pathlib import Path
import platform
import subprocess
import sys
import time
from typing import Optional

from evidence_validator import (
    REQUIRED_OWNER_BLOCKERS,
    REQUIRED_STAGES,
    ModelEvidenceError,
    validate_model_evidence,
)

DIR = Path(__file__).resolve().parent
STAGE_HELPER = DIR / "fixture_stage_helper.py"


class WorkflowRunnerError(ValueError):
    """Raised when workflow planning, stage execution, or evidence validation fails."""


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def run_workflow(
    work_dir: Path,
    *,
    mode: str = "fixture_only",
    stages_to_run: tuple[str, ...] = REQUIRED_STAGES,
    stage_faults: Optional[dict[str, str]] = None,
    stage_timeout_s: float = 5.0,
    max_log_bytes: int = 8192,
    owner_approvals: Optional[dict] = None,
) -> dict:
    """Run the bounded model preparation workflow and return validated evidence + cost summary."""
    t_setup_start = time.monotonic_ns()

    if mode == "real_backend":
        approvals = owner_approvals or {}
        missing = []
        for cid in REQUIRED_OWNER_BLOCKERS:
            if approvals.get(cid) is not True:
                missing.append(cid)
        for req in ("approvedNativeResourceApi", "dependencyLock", "registeredBModelCpuVerifier"):
            if approvals.get(req) is not True:
                missing.append(req)
        raise WorkflowRunnerError(
            "real_backend mode blocked: missing required approvals/verifiers: " + ", ".join(missing)
        )
    if mode != "fixture_only":
        raise WorkflowRunnerError(f"unsupported workflow mode: {mode!r}")

    if tuple(stages_to_run) != REQUIRED_STAGES:
        raise WorkflowRunnerError(
            f"workflow stages must execute in exact required order {list(REQUIRED_STAGES)}, got {list(stages_to_run)}"
        )

    work_dir.mkdir(parents=True, exist_ok=True)
    artifacts_dir = work_dir / "artifacts"
    artifacts_dir.mkdir(parents=True, exist_ok=True)
    faults = dict(stage_faults or {})
    setup_ms = (time.monotonic_ns() - t_setup_start) // 1_000_000

    t_ref_start = time.monotonic_ns()
    stage_records = []
    prev_sha = ""
    halted_error: Optional[str] = None

    for stage_name in stages_to_run:
        artifact_path = artifacts_dir / f"{stage_name}.json"
        fault = faults.get(stage_name, "none")
        argv = [
            sys.executable,
            str(STAGE_HELPER),
            "--stage",
            stage_name,
            "--output-artifact",
            str(artifact_path),
            "--upstream-sha256",
            prev_sha,
            "--fault",
            fault,
        ]

        try:
            proc = subprocess.run(
                argv,
                capture_output=True,
                timeout=stage_timeout_s,
            )
        except subprocess.TimeoutExpired as exc:
            halted_error = f"stage {stage_name!r} timed out after {stage_timeout_s}s"
            raise WorkflowRunnerError(halted_error) from exc

        if len(proc.stdout) > max_log_bytes or len(proc.stderr) > max_log_bytes:
            raise WorkflowRunnerError(
                f"stage {stage_name!r} output exceeded bounded log limit ({max_log_bytes} bytes; truncated)"
            )

        if proc.returncode != 0:
            raise WorkflowRunnerError(
                f"stage {stage_name!r} failed with exit status {proc.returncode}: "
                f"{proc.stderr.decode('utf-8', errors='replace').strip()}"
            )

        if not artifact_path.is_file():
            raise WorkflowRunnerError(f"stage {stage_name!r} exited 0 without producing artifact {artifact_path}")

        art_doc = json.loads(artifact_path.read_text(encoding="utf-8"))
        if art_doc.get("status") != "fixture_passed":
            raise WorkflowRunnerError(
                f"stage {stage_name!r} reported non-passing internal status {art_doc.get('status')!r} despite exit 0"
            )
        if art_doc.get("evidenceClass") != "fixture_only" or art_doc.get("realModelQualified") is not False:
            raise WorkflowRunnerError(
                f"stage {stage_name!r} emitted unauthorized real-model claim"
            )
        if art_doc.get("upstreamArtifactSha256") != prev_sha:
            raise WorkflowRunnerError(
                f"stage {stage_name!r} upstream artifact link mismatch: "
                f"expected {prev_sha!r}, got {art_doc.get('upstreamArtifactSha256')!r}"
            )

        art_sha = sha256_file(artifact_path)
        prev_sha = art_sha

        stage_records.append({
            "name": stage_name,
            "status": "fixture_passed",
            "argv": argv,
            "exitStatus": proc.returncode,
            "metrics": {
                "stdoutBytes": len(proc.stdout),
                "stderrBytes": len(proc.stderr),
                "logTruncated": False,
                "upstreamLinked": True,
            },
            "artifacts": [
                {
                    "path": artifact_path.relative_to(work_dir).as_posix(),
                    "bytes": artifact_path.stat().st_size,
                    "sha256": art_sha,
                }
            ],
        })

    reference_ms = (time.monotonic_ns() - t_ref_start) // 1_000_000

    evidence_doc = {
        "version": 1,
        "kind": "model-authoring-evidence",
        "evidenceClass": "fixture_only",
        "realModelQualified": False,
        "overallStatus": "fixture_passed",
        "backendSelected": False,
        "unresolvedOwnerInputs": list(REQUIRED_OWNER_BLOCKERS),
        "source": {
            "compilerVersion": "fixture-workflow-no-compiler-execution",
            "compilerSha256": sha256_file(STAGE_HELPER),
            "sourceManifestSha256": sha256_file(Path(__file__)),
        },
        "nativeLibrary": None,
        "environment": {
            "system": platform.system(),
            "machine": platform.machine(),
            "platform": platform.platform(),
            "pythonVersion": platform.python_version(),
            "cBackend": "unrun_fixture_workflow",
        },
        "experiment": {
            "experimentId": "p10-fixture-workflow-dryrun-v1",
            "seed": 20261120,
            "dtype": "fixture_rational",
            "shapes": {"X": [3, 2], "W": [2, 2], "b": [2]},
            "tolerancePolicyVersion": "grad-policy-v1",
            "tolerancePolicySha256": sha256_bytes(b"fixture-policy-placeholder"),
        },
        "stages": stage_records,
        "scopeLimits": [
            "Deterministic fixture-only workflow orchestration check; no real tensor backend, L001 model training, weights, or GPU execution has run.",
            "Real-backend mode remains blocked pending C01-C04 owner decisions and an independently registered B-MODEL-CPU verifier.",
        ],
    }
    evidence_path = work_dir / "workflow-evidence-v1.json"
    evidence_path.write_text(json.dumps(evidence_doc, indent=2, sort_keys=True) + "\n", encoding="utf-8")

    try:
        verdict = validate_model_evidence(evidence_path)
    except ModelEvidenceError as exc:
        raise WorkflowRunnerError(f"workflow evidence failed schema/semantic validation: {exc}") from exc

    return {
        "valid": True,
        "evidencePath": str(evidence_path),
        "evidenceSha256": sha256_file(evidence_path),
        "verdict": verdict,
        "costs": {
            "setupMs": setup_ms,
            "referenceFixtureMs": reference_ms,
            "realTrainingMs": None,
        },
    }
