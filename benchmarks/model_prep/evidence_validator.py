#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Strict validator for backend-neutral model-authoring evidence records (l001-p10-model-evidence-schema).

Validates evidence structure, required stages, finite numeric metrics, explicit
blocker states, and hash bindings. Refuses any real-model qualification, mock-as-real
promotion, compilation-only success claiming training/numerical passes, or selected
backend claims until an approved external Category-B numerical gate exists.
"""

import json
import math
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SCHEMA_PATH = Path(__file__).resolve().parent / "schemas/model-evidence-v1.json"

REQUIRED_STAGES = (
    "definition",
    "forward_loss",
    "gradient_check",
    "training",
    "heldout_evaluation",
    "checkpoint_save_reload",
    "inference",
    "native_deployment",
)

REQUIRED_OWNER_BLOCKERS = ("C01", "C02", "C03", "C04")


class ModelEvidenceError(ValueError):
    """Raised when a model-authoring evidence document fails strict validation."""


def _reject_nonfinite_constant(token: str):
    raise ModelEvidenceError(f"non-finite JSON numeric constant rejected: {token!r}")


def _assert_finite_tree(value, path: str = "$") -> None:
    if isinstance(value, bool) or value is None or isinstance(value, str):
        return
    if isinstance(value, (int, float)):
        if not math.isfinite(value):
            raise ModelEvidenceError(f"non-finite numeric value at {path}: {value!r}")
        return
    if isinstance(value, list):
        for i, item in enumerate(value):
            _assert_finite_tree(item, f"{path}[{i}]")
        return
    if isinstance(value, dict):
        for key, item in value.items():
            _assert_finite_tree(item, f"{path}.{key}")
        return
    raise ModelEvidenceError(f"unsupported value type at {path}: {type(value).__name__}")


def _validate_schema(doc_path: Path) -> None:
    proc = subprocess.run(
        [sys.executable, str(ROOT / "tests/validate_diagnostics.py"), str(SCHEMA_PATH), str(doc_path)],
        capture_output=True,
        text=True,
        timeout=15,
    )
    if proc.returncode != 0:
        raise ModelEvidenceError(f"model evidence schema error: {proc.stderr.strip()}")


def validate_model_evidence(doc_path: Path) -> dict:
    """Strictly validate a model-authoring evidence JSON file."""
    if not doc_path.is_file():
        raise ModelEvidenceError(f"evidence document missing: {doc_path}")

    raw_text = doc_path.read_text(encoding="utf-8")
    try:
        doc = json.loads(raw_text, parse_constant=_reject_nonfinite_constant)
    except json.JSONDecodeError as exc:
        raise ModelEvidenceError(f"invalid JSON in {doc_path}: {exc}") from exc

    _assert_finite_tree(doc)

    # Explicit semantic guardrails before schema validation for clear failure reasons.
    if doc.get("realModelQualified") is not False:
        raise ModelEvidenceError("realModelQualified=true is rejected without an approved external numerical gate")
    if doc.get("backendSelected") is not False:
        raise ModelEvidenceError("backendSelected=true is rejected before C01/C02 approval")
    if doc.get("evidenceClass") not in ("fixture_only", "unrun", "blocked"):
        raise ModelEvidenceError(f"unauthorized or mock-as-real evidenceClass: {doc.get('evidenceClass')!r}")
    if doc.get("overallStatus") == "passed":
        raise ModelEvidenceError("unqualified overallStatus='passed' is rejected; use fixture_passed/unrun/blocked/failed")

    _validate_schema(doc_path)

    unresolved = doc["unresolvedOwnerInputs"]
    missing_blockers = [cid for cid in REQUIRED_OWNER_BLOCKERS if cid not in unresolved]
    if missing_blockers:
        raise ModelEvidenceError(f"missing unresolved Category-C blockers: {missing_blockers}")

    if not doc["scopeLimits"]:
        raise ModelEvidenceError("scopeLimits must explicitly state preparation-only boundaries")

    stages = doc["stages"]
    stage_names = [s["name"] for s in stages]
    if len(stage_names) != len(set(stage_names)):
        raise ModelEvidenceError(f"duplicate stages detected: {stage_names}")
    if tuple(stage_names) != REQUIRED_STAGES:
        raise ModelEvidenceError(
            f"stages must match exact required sequence {list(REQUIRED_STAGES)}, got {stage_names}"
        )

    evidence_class = doc["evidenceClass"]
    overall_status = doc["overallStatus"]

    # Check consistency between stage statuses, argv/exitStatus, and overallStatus.
    statuses = [s["status"] for s in stages]
    for stage in stages:
        st = stage["status"]
        if st == "fixture_passed":
            if evidence_class != "fixture_only":
                raise ModelEvidenceError(
                    f"stage {stage['name']!r} cannot be fixture_passed under evidenceClass={evidence_class!r}"
                )
            if not stage["argv"]:
                raise ModelEvidenceError(f"fixture_passed stage {stage['name']!r} must record exact argv")
            if stage["exitStatus"] != 0:
                raise ModelEvidenceError(f"fixture_passed stage {stage['name']!r} must have exitStatus=0")
            if not stage["artifacts"]:
                raise ModelEvidenceError(f"fixture_passed stage {stage['name']!r} must retain hashed artifacts")
            if stage["metrics"].get("compileOnly") is True and stage["name"] in (
                "gradient_check", "training", "heldout_evaluation", "checkpoint_save_reload", "inference"
            ):
                raise ModelEvidenceError(
                    f"compilation-only success cannot qualify stage {stage['name']!r}"
                )
        elif st in ("unrun", "blocked"):
            if stage["exitStatus"] is not None:
                raise ModelEvidenceError(f"{st} stage {stage['name']!r} must have exitStatus=null")
            if stage["metrics"].get("realNumericalPass") is True:
                raise ModelEvidenceError(f"{st} stage {stage['name']!r} cannot claim realNumericalPass")

    if overall_status == "fixture_passed":
        if evidence_class != "fixture_only":
            raise ModelEvidenceError("overallStatus=fixture_passed requires evidenceClass=fixture_only")
        if any(st != "fixture_passed" for st in statuses):
            raise ModelEvidenceError(f"overallStatus=fixture_passed requires all stages fixture_passed, got {statuses}")
    elif overall_status == "unrun":
        if evidence_class not in ("unrun", "blocked"):
            raise ModelEvidenceError("overallStatus=unrun incompatible with fixture_only")
        if any(st == "fixture_passed" for st in statuses):
            raise ModelEvidenceError("overallStatus=unrun cannot contain fixture_passed stages")
    elif overall_status == "blocked":
        if not any(st == "blocked" for st in statuses) and evidence_class != "blocked":
            raise ModelEvidenceError("overallStatus=blocked requires blocked evidenceClass or a blocked stage")
    elif overall_status == "failed":
        if not any(st == "failed" for st in statuses):
            raise ModelEvidenceError("overallStatus=failed requires at least one failed stage")

    return {
        "valid": True,
        "evidenceClass": evidence_class,
        "overallStatus": overall_status,
        "realModelQualified": False,
        "backendSelected": False,
        "stageCount": len(stages),
        "unresolvedOwnerInputs": list(unresolved),
    }
