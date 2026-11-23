#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted central finite-difference gradient-policy validator checks (l001-p10-gradient-check-protocol)."""

import copy
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
PREP = ROOT / "benchmarks/model_prep"
sys.path.insert(0, str(PREP))

from gradient_check import (  # noqa: E402
    GradientPolicyError,
    canonical_policy_hash,
    run_gradient_check,
    validate_gradient_receipt,
    validate_policy,
)
from rational_oracle import (  # noqa: E402
    evaluate_exact,
    flatten_grads,
    flatten_params,
    inject_missing_reduction_scale_grad,
    inject_transposed_w_grad,
    inject_wrong_sign_grad,
)

FIXTURES_PATH = PREP / "oracle_fixtures-v1.json"


def make_policy() -> dict:
    policy = {
        "policyVersion": "grad-policy-v1",
        "dtype": "float64",
        "perturbationSchedule": [1e-5, 1e-6],
        "absTol": 1e-6,
        "relTol": 1e-5,
        "maxL2NormTol": 1e-5,
        "requireAllCoordinates": True,
        "requireFinite": True,
        "differentiableTestPoint": True,
        "seed": 20261120,
        "tunedFromCandidate": False,
    }
    policy["policySha256"] = canonical_policy_hash(policy)
    return policy


def main():
    if not __debug__:
        raise SystemExit("model_gradient_protocol checks require assertions; Python -O is not permitted")

    cases = 0
    doc = json.loads(FIXTURES_PATH.read_text(encoding="utf-8"))
    policy = make_policy()
    validate_policy(policy)
    cases += 1

    # 1. Valid exact-oracle candidate gradients pass central finite-difference check & receipt validation
    square_fixture = doc["fixtures"][1]  # square-2x2-multioutput (batch=3, k=2)
    for fix in doc["fixtures"]:
        X, Y = fix["inputs"]["X"], fix["inputs"]["Y"]
        W, Q, b = fix["params"]["W"], fix["params"]["Q"], fix["params"]["b"]
        ev = evaluate_exact(X, Y, W, Q, b)
        names, _ = flatten_params(W, Q, b)
        cand = {name: float(g) for name, g in zip(names, flatten_grads(ev))}
        receipt = run_gradient_check(fix, cand, policy)
        verdict = validate_gradient_receipt(receipt, expected_coordinates=names)
        assert verdict["valid"] is True
        assert verdict["evidenceClass"] == "oracle_policy_unit_only"
        assert verdict["realBackendTested"] is False
        assert receipt["chosenNetworkTested"] is False and receipt["gpuTested"] is False
        assert receipt["policy"]["policySha256"] == policy["policySha256"]
        cases += 1

    # Prepare base candidate for square-2x2-multioutput negative checks
    X, Y = square_fixture["inputs"]["X"], square_fixture["inputs"]["Y"]
    W, Q, b = square_fixture["params"]["W"], square_fixture["params"]["Q"], square_fixture["params"]["b"]
    ev = evaluate_exact(X, Y, W, Q, b)
    names, _ = flatten_params(W, Q, b)
    exact_cand = {name: float(g) for name, g in zip(names, flatten_grads(ev))}
    valid_receipt = run_gradient_check(square_fixture, exact_cand, policy)

    def must_reject(label: str, fn):
        nonlocal cases
        try:
            fn()
        except GradientPolicyError:
            cases += 1
        else:
            raise AssertionError(f"gradient protocol unexpectedly accepted fault: {label}")

    # 2. Candidate gradient faults
    wrong_sign = {name: float(g) for name, g in zip(names, inject_wrong_sign_grad(ev))}
    must_reject("wrong_sign", lambda: run_gradient_check(square_fixture, wrong_sign, policy))

    unscaled = {name: float(g) for name, g in zip(names, inject_missing_reduction_scale_grad(ev, len(X), len(b)))}
    must_reject("missing_reduction_scale", lambda: run_gradient_check(square_fixture, unscaled, policy))

    transposed = {name: float(g) for name, g in zip(names, inject_transposed_w_grad(ev))}
    must_reject("transposed_w_grad", lambda: run_gradient_check(square_fixture, transposed, policy))

    nan_cand = dict(exact_cand)
    nan_cand[names[0]] = float("nan")
    must_reject("nan_gradient", lambda: run_gradient_check(square_fixture, nan_cand, policy))

    inf_cand = dict(exact_cand)
    inf_cand[names[1]] = float("inf")
    must_reject("inf_gradient", lambda: run_gradient_check(square_fixture, inf_cand, policy))

    omitted = dict(exact_cand)
    omitted.pop(names[-1])
    must_reject("omitted_coordinate", lambda: run_gradient_check(square_fixture, omitted, policy))

    # 3. Policy faults (missing fields, too-loose tolerances, candidate-tuned thresholds, bad hash, bad eps)
    bad_loose_abs = copy.deepcopy(policy)
    bad_loose_abs["absTol"] = 0.5
    bad_loose_abs["policySha256"] = canonical_policy_hash(bad_loose_abs)
    must_reject("too_loose_abs_tol", lambda: validate_policy(bad_loose_abs))

    bad_loose_rel = copy.deepcopy(policy)
    bad_loose_rel["relTol"] = 0.25
    bad_loose_rel["policySha256"] = canonical_policy_hash(bad_loose_rel)
    must_reject("too_loose_rel_tol", lambda: validate_policy(bad_loose_rel))

    bad_tuned = copy.deepcopy(policy)
    bad_tuned["tunedFromCandidate"] = True
    bad_tuned["policySha256"] = canonical_policy_hash(bad_tuned)
    must_reject("tuned_from_candidate", lambda: validate_policy(bad_tuned))

    bad_eps = copy.deepcopy(policy)
    bad_eps["perturbationSchedule"] = [0.0]
    bad_eps["policySha256"] = canonical_policy_hash(bad_eps)
    must_reject("zero_eps", lambda: validate_policy(bad_eps))

    bad_hash = copy.deepcopy(policy)
    bad_hash["absTol"] = 5e-6  # mutated without updating policySha256
    must_reject("tampered_policy_hash", lambda: validate_policy(bad_hash))

    missing_field = copy.deepcopy(policy)
    missing_field.pop("perturbationSchedule")
    must_reject("missing_policy_field", lambda: validate_policy(missing_field))

    # 4. Receipt tamper / fake-real-backend faults
    fake_real = copy.deepcopy(valid_receipt)
    fake_real["realBackendTested"] = True
    must_reject("fake_real_backend_receipt", lambda: validate_gradient_receipt(fake_real))

    fake_gpu = copy.deepcopy(valid_receipt)
    fake_gpu["gpuTested"] = True
    must_reject("fake_gpu_receipt", lambda: validate_gradient_receipt(fake_gpu))

    partial_receipt = copy.deepcopy(valid_receipt)
    partial_receipt["testedCoordinates"] = names[:-1]
    must_reject("partial_receipt_coverage", lambda: validate_gradient_receipt(partial_receipt, expected_coordinates=names))

    assert cases > 0
    print("Model gradient protocol: finite-difference checks, policy bindings and negative rejections passed")
    print(f"L001_CASES={cases}")


if __name__ == "__main__":
    main()
