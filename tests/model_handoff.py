#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted preparation-stage handoff and false-promotion checks (l001-p10-model-handoff)."""

import copy
import json
import os
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
PREP = ROOT / "benchmarks/model_prep"
sys.path.insert(0, str(PREP))

from handoff_validator import (  # noqa: E402
    STATUS_PATH,
    HandoffError,
    evaluate_promotion_claim,
    query_compiler_capabilities,
    validate_preparation_handoff,
)


def main():
    if not __debug__:
        raise SystemExit("model_handoff checks require assertions; Python -O is not permitted")

    compiler_env = os.environ.get("L001_TEST_COMPILER")
    if not compiler_env:
        raise AssertionError("model_handoff requires L001_TEST_COMPILER")
    compiler = Path(compiler_env)

    cases = 0
    caps = query_compiler_capabilities(compiler)
    status_doc = json.loads(STATUS_PATH.read_text(encoding="utf-8"))

    # 1. Valid preparation status reconciles against actual l001c capabilities and suite registries
    verdict = validate_preparation_handoff(status_doc, caps, root=ROOT)
    assert verdict["valid"] is True
    assert verdict["preparationSuiteCount"] == 10
    assert verdict["realModelQualified"] is False
    assert verdict["fullBaselineReady"] is False
    cases += 1

    # Confirm Phase 9/10 READMEs exist
    assert (ROOT / "benchmarks/app_comparison/README.md").is_file()
    assert (ROOT / "benchmarks/model_prep/README.md").is_file()
    cases += 1

    def must_reject(label: str, fn):
        nonlocal cases
        try:
            fn()
        except HandoffError:
            cases += 1
        else:
            raise AssertionError(f"handoff validator unexpectedly accepted false promotion: {label}")

    # 2. Reject promoting model/tensor/training/GPU capabilities into implemented/passed
    for key in ("tensorTypes", "autodiffBackend", "l001ModelTraining", "checkpointWeightReload", "gpuExecution"):
        mutated = copy.deepcopy(status_doc)
        mutated["realModelCapabilities"][key] = "implemented"
        must_reject(f"promote_{key}", lambda m=mutated: validate_preparation_handoff(m, caps, root=ROOT))

    # 3. Reject hiding Category-C blockers or unregistered Category-B gaps
    resolved_c01 = copy.deepcopy(status_doc)
    resolved_c01["blockedOwnerDecisions"][0]["status"] = "resolved"
    must_reject("premature_c01_resolved", lambda: validate_preparation_handoff(resolved_c01, caps, root=ROOT))

    dropped_b = copy.deepcopy(status_doc)
    dropped_b["unregisteredExternalVerifiers"].remove("B-MODEL-CPU")
    must_reject("dropped_b_model_cpu", lambda: validate_preparation_handoff(dropped_b, caps, root=ROOT))

    # 4. Reject false promotion of local GCC or Phase 9/10 fixture passes into real external/model acceptance
    for src, target in (
        ("local_gcc_aggregate", "real_numerical_gradients"),
        ("phase10_fixture", "real_checkpoint_reload"),
        ("phase10_fixture", "trained_model"),
        ("oracle_unit_only", "gpu_execution"),
        ("local_gcc_aggregate", "windows_platform_acceptance"),
        ("phase9_fixture", "clang_parity_acceptance"),
        ("local_gcc_aggregate", "full_m0_m5_baseline"),
    ):
        must_reject(
            f"false_promo_{src}_to_{target}",
            lambda s=src, t=target: evaluate_promotion_claim({"evidenceSource": s, "claimedAcceptance": t}),
        )

    # 5. Reject claiming acceptance for any unregistered Category-B verifier
    must_reject(
        "unregistered_b_model_gpu",
        lambda: evaluate_promotion_claim({"requiresUnregisteredGate": "B-MODEL-GPU"}),
    )

    # 6. Reject tampered compiler capabilities claiming full_baseline or tensor_backend
    bad_caps = copy.deepcopy(caps)
    bad_caps["verification"]["full_baseline"] = "passed"
    must_reject("tampered_full_baseline_cap", lambda: validate_preparation_handoff(status_doc, bad_caps, root=ROOT))

    assert cases > 0
    print("Model handoff: preparation status reconciliation, blocker inventory and false-promotion guards passed")
    print(f"L001_CASES={cases}")


if __name__ == "__main__":
    main()
