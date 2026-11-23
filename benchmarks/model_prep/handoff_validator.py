#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Preparation-stage handoff and false-promotion validator (l001-p10-model-handoff).

Reconciles benchmarks/model_prep/preparation-status-v1.json against live
`l001c capabilities --json`, `schemas/capabilities-v1.json`, `tests/all.sh`,
and `tests/external/native-suite-inventory-v1.json`. Rejects any attempt to
promote local GCC or fixture passes into numerical, checkpoint, trained-model,
GPU, external-platform, or full-baseline claims.
"""

import json
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
DIR = Path(__file__).resolve().parent
STATUS_PATH = DIR / "preparation-status-v1.json"

REQUIRED_UNSUPPORTED_MODEL_KEYS = (
    "tensorTypes",
    "autodiffBackend",
    "l001ModelTraining",
    "checkpointWeightReload",
    "gpuExecution",
    "distributedTraining",
)
FORBIDDEN_PROMOTED_VALUES = {"implemented", "passed", "verified", "qualified", "supported"}
REQUIRED_BLOCKERS = {"C01", "C02", "C03", "C04", "C05", "C06"}
REQUIRED_UNREGISTERED_GATES = {
    "B-APP",
    "B-MODEL-CPU",
    "B-MODEL-SAFETY",
    "B-MODEL-PLATFORMS",
    "B-MODEL-GPU",
    "B-MODEL-PERFORMANCE",
}


class HandoffError(ValueError):
    """Raised when preparation status contradicts compiler capabilities or overclaims evidence."""


def _registered_suites(root: Path) -> set[str]:
    text = (root / "tests/all.sh").read_text(encoding="utf-8")
    return set(re.findall(r"^\s+(tests/[a-z0-9_]+\.sh)$", text, re.M))


def _classified_suites(root: Path) -> set[str]:
    inv = json.loads((root / "tests/external/native-suite-inventory-v1.json").read_text(encoding="utf-8"))
    return set(inv["selectedBackend"]) | set(inv["fixedGccProtocol"]) | set(inv["nonNative"])


def validate_preparation_handoff(
    status_doc: dict,
    compiler_capabilities: dict,
    *,
    root: Path = ROOT,
) -> dict:
    """Validate preparation status against compiler capabilities and suite registries."""
    if status_doc.get("version") != 1 or status_doc.get("kind") != "model-preparation-handoff-status":
        raise HandoffError("invalid preparation-status version/kind")

    # 1. Verify compiler capabilities remain strictly conservative and match snapshot
    snapshot = json.loads((root / "schemas/capabilities-v1.json").read_text(encoding="utf-8"))
    if compiler_capabilities != snapshot:
        raise HandoffError("compiler capabilities differ from checked schemas/capabilities-v1.json")
    verification = compiler_capabilities.get("verification", {})
    if verification.get("full_baseline") != "not_implemented":
        raise HandoffError("compiler capabilities overclaim full_baseline")
    unsupported = set(compiler_capabilities.get("unsupported", []))
    if not {"windows_target", "formal_verification"} <= unsupported:
        raise HandoffError("compiler capabilities dropped conservative unsupported boundaries")
    implemented = set(compiler_capabilities.get("implemented", []))
    for forbidden_cap in ("tensor_backend", "autodiff", "gpu_runtime", "model_training"):
        if forbidden_cap in implemented:
            raise HandoffError(f"compiler capabilities prematurely claim {forbidden_cap}")

    # 2. Verify all model/tensor/training/GPU capabilities remain unsupported/unrun
    model_caps = status_doc.get("realModelCapabilities", {})
    for key in REQUIRED_UNSUPPORTED_MODEL_KEYS:
        val = model_caps.get(key)
        if not isinstance(val, str) or not val or val.lower() in FORBIDDEN_PROMOTED_VALUES:
            raise HandoffError(f"realModelCapabilities.{key} overclaims support: {val!r}")

    # 3. Verify every declared Phase 9/10 preparation suite exists, is registered, and is classified
    registered = _registered_suites(root)
    classified = _classified_suites(root)
    prep_items = status_doc.get("implementedLocalPreparation", [])
    if len(prep_items) < 10:
        raise HandoffError(f"expected all 10 Phase 9+10 preparation items, got {len(prep_items)}")
    for item in prep_items:
        suite = item.get("suite")
        if not isinstance(suite, str) or not (root / suite).is_file():
            raise HandoffError(f"preparation suite missing on disk: {suite!r}")
        if suite not in registered:
            raise HandoffError(f"preparation suite not registered in tests/all.sh: {suite!r}")
        if suite not in classified:
            raise HandoffError(f"preparation suite not classified in native-suite-inventory-v1.json: {suite!r}")

    # 4. Verify all Category-C owner decisions and Category-B verifier gaps stay explicit
    blockers = status_doc.get("blockedOwnerDecisions", [])
    blocker_map = {b.get("id"): b.get("status") for b in blockers if isinstance(b, dict)}
    if not REQUIRED_BLOCKERS <= set(blocker_map):
        raise HandoffError(f"missing owner decision blockers: {sorted(REQUIRED_BLOCKERS - set(blocker_map))}")
    for cid in REQUIRED_BLOCKERS:
        if blocker_map[cid] != "unresolved":
            raise HandoffError(f"owner decision {cid} cannot be marked {blocker_map[cid]!r} by preparation handoff")

    unregistered = set(status_doc.get("unregisteredExternalVerifiers", []))
    if not REQUIRED_UNREGISTERED_GATES <= unregistered:
        raise HandoffError(f"missing unregistered Category-B gaps: {sorted(REQUIRED_UNREGISTERED_GATES - unregistered)}")

    if status_doc.get("blockedRealModelMilestones") != ["M01", "M02", "M03", "M04", "M05", "M06", "M07"]:
        raise HandoffError("blockedRealModelMilestones must explicitly retain M01..M07")

    if not status_doc.get("nonClaims"):
        raise HandoffError("nonClaims must explicitly state evidence boundaries")

    return {
        "valid": True,
        "preparationSuiteCount": len(prep_items),
        "unresolvedOwnerDecisions": sorted(REQUIRED_BLOCKERS),
        "unregisteredVerifierGaps": sorted(unregistered),
        "realModelQualified": False,
        "fullBaselineReady": False,
    }


def evaluate_promotion_claim(claim: dict) -> None:
    """Fail-closed guard rejecting promotion of local GCC or fixture passes into external/model acceptance."""
    source = claim.get("evidenceSource")
    target = claim.get("claimedAcceptance")
    if source in ("local_gcc_aggregate", "phase9_fixture", "phase10_fixture", "oracle_unit_only"):
        if target in (
            "real_numerical_gradients",
            "real_checkpoint_reload",
            "trained_model",
            "gpu_execution",
            "windows_platform_acceptance",
            "clang_parity_acceptance",
            "full_m0_m5_baseline",
        ):
            raise HandoffError(
                f"false promotion rejected: {source!r} cannot certify {target!r}"
            )
    if claim.get("requiresUnregisteredGate") in REQUIRED_UNREGISTERED_GATES:
        raise HandoffError(
            f"cannot claim acceptance for unregistered gate {claim['requiresUnregisteredGate']!r}"
        )


def query_compiler_capabilities(compiler: Path) -> dict:
    proc = subprocess.run([str(compiler.resolve()), "capabilities", "--json"], capture_output=True, text=True, timeout=15)
    if proc.returncode != 0 or proc.stderr:
        raise HandoffError(f"l001c capabilities --json failed: {proc.stderr}")
    return json.loads(proc.stdout)
