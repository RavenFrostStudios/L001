#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Central finite-difference gradient-check protocol and receipt validator (l001-p10-gradient-check-protocol).

Validates candidate gradients against the bounded exact rational polynomial
oracle using central finite differences `(f(theta + h*e_i) - f(theta - h*e_i)) / (2*h)`.
Requires a predeclared, hash-bound policy (never tuned from candidate results)
and strictly marks all outputs as oracle-policy unit evidence only (never a real
tensor backend or GPU gradient pass).
"""

from fractions import Fraction
import hashlib
import json
import math
from typing import Optional

from rational_oracle import (
    evaluate_exact,
    flatten_params,
    unflatten_params,
)

# Conservative upper limits so too-loose policies fail closed.
MAX_ALLOWED_EPS = 1e-2
MIN_ALLOWED_EPS = 1e-9
MAX_ALLOWED_ABS_TOL = 1e-4
MAX_ALLOWED_REL_TOL = 1e-3
MAX_ALLOWED_L2_TOL = 1e-3


class GradientPolicyError(ValueError):
    """Raised when a gradient policy, candidate vector, or receipt violates requirements."""


def canonical_policy_hash(policy: dict) -> str:
    body = {k: v for k, v in policy.items() if k != "policySha256"}
    return hashlib.sha256(json.dumps(body, sort_keys=True, separators=(",", ":")).encode("utf-8")).hexdigest()


def validate_policy(policy: dict) -> dict:
    """Validate a declared gradient-check policy before evaluating any candidate."""
    if not isinstance(policy, dict):
        raise GradientPolicyError("gradient policy must be a JSON object")
    required = (
        "policyVersion",
        "dtype",
        "perturbationSchedule",
        "absTol",
        "relTol",
        "maxL2NormTol",
        "requireAllCoordinates",
        "requireFinite",
        "differentiableTestPoint",
        "seed",
        "tunedFromCandidate",
        "policySha256",
    )
    for key in required:
        if key not in policy:
            raise GradientPolicyError(f"gradient policy missing required field: {key}")

    if policy["policyVersion"] != "grad-policy-v1":
        raise GradientPolicyError(f"unsupported gradient policyVersion: {policy['policyVersion']!r}")
    if policy["dtype"] not in ("float64", "float32"):
        raise GradientPolicyError(f"unsupported dtype: {policy['dtype']!r}")
    if policy["tunedFromCandidate"] is not False:
        raise GradientPolicyError("gradient thresholds must never be tuned from candidate results")
    if policy["requireAllCoordinates"] is not True:
        raise GradientPolicyError("policy must require full coordinate coverage")
    if policy["requireFinite"] is not True:
        raise GradientPolicyError("policy must require finite values")
    if policy["differentiableTestPoint"] is not True:
        raise GradientPolicyError("policy must declare a differentiable test point")
    if not isinstance(policy["seed"], int) or isinstance(policy["seed"], bool) or policy["seed"] < 0:
        raise GradientPolicyError("policy seed must be a non-negative integer")

    schedule = policy["perturbationSchedule"]
    if not isinstance(schedule, list) or not schedule:
        raise GradientPolicyError("perturbationSchedule must be a non-empty list")
    for h in schedule:
        if isinstance(h, bool) or not isinstance(h, (int, float)) or not math.isfinite(h):
            raise GradientPolicyError(f"invalid perturbation step: {h!r}")
        if not (MIN_ALLOWED_EPS <= h <= MAX_ALLOWED_EPS):
            raise GradientPolicyError(f"perturbation step {h} out of allowed range [{MIN_ALLOWED_EPS}, {MAX_ALLOWED_EPS}]")

    for name, cap in (
        ("absTol", MAX_ALLOWED_ABS_TOL),
        ("relTol", MAX_ALLOWED_REL_TOL),
        ("maxL2NormTol", MAX_ALLOWED_L2_TOL),
    ):
        val = policy[name]
        if isinstance(val, bool) or not isinstance(val, (int, float)) or not math.isfinite(val):
            raise GradientPolicyError(f"{name} must be finite numeric")
        if val <= 0.0 or val > cap:
            raise GradientPolicyError(f"{name}={val} is non-positive or too loose (max allowed {cap})")

    expected_hash = canonical_policy_hash(policy)
    if policy["policySha256"] != expected_hash:
        raise GradientPolicyError("policySha256 does not match declared policy fields")
    return policy


def central_finite_difference(
    x_raw,
    y_raw,
    w_raw,
    q_raw,
    b_raw,
    eps: float,
) -> tuple[list[str], list[float]]:
    """Compute central finite-difference gradients for all flattened coordinates."""
    if not math.isfinite(eps) or eps <= 0.0:
        raise GradientPolicyError(f"invalid finite-difference eps: {eps!r}")
    names, base_vals = flatten_params(w_raw, q_raw, b_raw)
    d = len(w_raw)
    k = len(b_raw)
    h_frac = Fraction.from_float(eps)
    two_h = 2.0 * eps

    fd_grads: list[float] = []
    for idx in range(len(base_vals)):
        plus = list(base_vals)
        minus = list(base_vals)
        plus[idx] = base_vals[idx] + h_frac
        minus[idx] = base_vals[idx] - h_frac
        wp, qp, bp = unflatten_params(plus, d, k)
        wm, qm, bm = unflatten_params(minus, d, k)
        loss_p = float(evaluate_exact(x_raw, y_raw, wp, qp, bp).loss)
        loss_m = float(evaluate_exact(x_raw, y_raw, wm, qm, bm).loss)
        if not (math.isfinite(loss_p) and math.isfinite(loss_m)):
            raise GradientPolicyError(f"non-finite objective during finite-difference perturbation at {names[idx]}")
        fd_grads.append((loss_p - loss_m) / two_h)
    return names, fd_grads


def run_gradient_check(
    fixture: dict,
    candidate_grads: dict[str, float],
    policy: dict,
) -> dict:
    """Compare named candidate gradients against central finite differences under a declared policy."""
    validate_policy(policy)
    inputs = fixture["inputs"]
    params = fixture["params"]
    x_raw, y_raw = inputs["X"], inputs["Y"]
    w_raw, q_raw, b_raw = params["W"], params["Q"], params["b"]

    names, _ = flatten_params(w_raw, q_raw, b_raw)
    if set(candidate_grads.keys()) != set(names):
        missing = sorted(set(names) - set(candidate_grads.keys()))
        extra = sorted(set(candidate_grads.keys()) - set(names))
        raise GradientPolicyError(f"coordinate coverage mismatch: missing={missing}, extra={extra}")

    for name in names:
        val = candidate_grads[name]
        if isinstance(val, bool) or not isinstance(val, (int, float)) or not math.isfinite(val):
            raise GradientPolicyError(f"non-finite candidate gradient at coordinate {name}: {val!r}")

    schedule_results = []
    overall_max_abs = 0.0
    overall_max_rel = 0.0
    overall_max_l2 = 0.0

    for eps in policy["perturbationSchedule"]:
        _, fd_vals = central_finite_difference(x_raw, y_raw, w_raw, q_raw, b_raw, eps)
        sq_err_sum = 0.0
        max_abs = 0.0
        max_rel = 0.0
        per_coord = []

        for name, fd in zip(names, fd_vals):
            cand = float(candidate_grads[name])
            abs_err = abs(cand - fd)
            denom = max(abs(cand), abs(fd), 1e-12)
            rel_err = abs_err / denom
            sq_err_sum += abs_err * abs_err
            max_abs = max(max_abs, abs_err)
            max_rel = max(max_rel, rel_err)

            coord_ok = (abs_err <= policy["absTol"]) or (rel_err <= policy["relTol"])
            if not coord_ok:
                raise GradientPolicyError(
                    f"gradient check failed at {name} (eps={eps}): cand={cand}, fd={fd}, "
                    f"abs_err={abs_err}, rel_err={rel_err}"
                )
            per_coord.append({
                "coordinate": name,
                "candidate": cand,
                "finiteDiff": fd,
                "absErr": abs_err,
                "relErr": rel_err,
            })

        l2_err = math.sqrt(sq_err_sum)
        if l2_err > policy["maxL2NormTol"]:
            raise GradientPolicyError(f"L2 gradient error {l2_err} exceeds tolerance {policy['maxL2NormTol']}")

        overall_max_abs = max(overall_max_abs, max_abs)
        overall_max_rel = max(overall_max_rel, max_rel)
        overall_max_l2 = max(overall_max_l2, l2_err)
        schedule_results.append({
            "eps": eps,
            "maxAbsErr": max_abs,
            "maxRelErr": max_rel,
            "l2Err": l2_err,
            "coordinates": per_coord,
        })

    return {
        "version": 1,
        "kind": "gradient-check-receipt",
        "evidenceClass": "oracle_policy_unit_only",
        "realBackendTested": False,
        "chosenNetworkTested": False,
        "gpuTested": False,
        "fixtureId": fixture["id"],
        "policy": dict(policy),
        "testedCoordinates": names,
        "maxAbsErr": overall_max_abs,
        "maxRelErr": overall_max_rel,
        "maxL2Err": overall_max_l2,
        "scheduleResults": schedule_results,
        "scopeNote": "Development-side polynomial oracle gradient-policy unit check only; no real tensor backend, chosen network, or GPU gradient check has run.",
    }


def validate_gradient_receipt(receipt: dict, expected_coordinates: Optional[list[str]] = None) -> dict:
    """Revalidate a retained gradient-check receipt fail-closed."""
    if not isinstance(receipt, dict):
        raise GradientPolicyError("receipt must be a JSON object")
    if receipt.get("version") != 1 or receipt.get("kind") != "gradient-check-receipt":
        raise GradientPolicyError("invalid gradient receipt version/kind")
    if receipt.get("evidenceClass") != "oracle_policy_unit_only":
        raise GradientPolicyError(f"unauthorized evidenceClass: {receipt.get('evidenceClass')!r}")
    if receipt.get("realBackendTested") is not False or receipt.get("chosenNetworkTested") is not False or receipt.get("gpuTested") is not False:
        raise GradientPolicyError("unit gradient receipt cannot claim real backend, chosen network, or GPU testing")

    policy = validate_policy(receipt.get("policy"))
    coords = receipt.get("testedCoordinates")
    if not isinstance(coords, list) or not coords or len(coords) != len(set(coords)):
        raise GradientPolicyError("testedCoordinates must be a non-empty list of unique coordinate names")
    if expected_coordinates is not None and set(coords) != set(expected_coordinates):
        raise GradientPolicyError("receipt omitted required coordinates")

    for field in ("maxAbsErr", "maxRelErr", "maxL2Err"):
        val = receipt.get(field)
        if isinstance(val, bool) or not isinstance(val, (int, float)) or not math.isfinite(val) or val < 0.0:
            raise GradientPolicyError(f"invalid non-finite or negative summary metric {field}: {val!r}")
    if receipt["maxL2Err"] > policy["maxL2NormTol"]:
        raise GradientPolicyError("receipt maxL2Err exceeds declared policy tolerance")

    schedule_results = receipt.get("scheduleResults")
    if not isinstance(schedule_results, list) or len(schedule_results) != len(policy["perturbationSchedule"]):
        raise GradientPolicyError("scheduleResults must cover every declared perturbation step")
    for item in schedule_results:
        item_coords = [c["coordinate"] for c in item.get("coordinates", [])]
        if item_coords != coords:
            raise GradientPolicyError("schedule result coordinates disagree with testedCoordinates")
        for c in item["coordinates"]:
            for k in ("candidate", "finiteDiff", "absErr", "relErr"):
                v = c.get(k)
                if isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v):
                    raise GradientPolicyError(f"non-finite gradient entry {k}={v!r}")
            if c["absErr"] > policy["absTol"] and c["relErr"] > policy["relTol"]:
                raise GradientPolicyError(f"coordinate {c['coordinate']} exceeds both absTol and relTol")

    return {
        "valid": True,
        "evidenceClass": "oracle_policy_unit_only",
        "realBackendTested": False,
        "coordinateCount": len(coords),
        "policySha256": policy["policySha256"],
    }
