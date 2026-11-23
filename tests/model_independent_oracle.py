#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted exact rational arithmetic and derivative oracle checks (l001-p10-independent-oracle)."""

from fractions import Fraction
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
PREP = ROOT / "benchmarks/model_prep"
sys.path.insert(0, str(PREP))

from rational_oracle import (  # noqa: E402
    MAX_BATCH,
    MAX_IN_DIM,
    OracleBoundError,
    evaluate_exact,
    fixture_fingerprint,
    flatten_grads,
    frac_str,
    inject_missing_reduction_scale_grad,
    inject_transposed_w_grad,
    inject_wrong_sign_grad,
    to_frac,
)

FIXTURES_PATH = PREP / "oracle_fixtures-v1.json"


def independent_exact_difference_quotient(x_raw, y_raw, w_raw, q_raw, b_raw, h: Fraction):
    """Independent algebraic check using exact rational central differences.

    For any quadratic polynomial in (W, Q, b), the exact central difference
    (L(theta + h) - L(theta - h)) / (2h) equals the exact analytical derivative
    with ZERO truncation error!
    """
    from rational_oracle import flatten_params, unflatten_params

    _, vals = flatten_params(w_raw, q_raw, b_raw)
    d, k = len(w_raw), len(b_raw)
    out = []
    for idx in range(len(vals)):
        p = list(vals)
        m = list(vals)
        p[idx] = vals[idx] + h
        m[idx] = vals[idx] - h
        lp = evaluate_exact(x_raw, y_raw, *unflatten_params(p, d, k)).loss
        lm = evaluate_exact(x_raw, y_raw, *unflatten_params(m, d, k)).loss
        out.append((lp - lm) / (Fraction(2) * h))
    return out


def main():
    if not __debug__:
        raise SystemExit("model_independent_oracle checks require assertions; Python -O is not permitted")

    cases = 0
    doc = json.loads(FIXTURES_PATH.read_text(encoding="utf-8"))
    assert doc["version"] == 1
    assert doc["evidenceClass"] == "oracle_unit_only"
    assert doc["realBackendQualified"] is False
    cases += 1

    # 1. Hand-derived algebraic check on affine-1d-scalar:
    # X=[[2]], Y=[[2]], W=[[3/2]], Q=[[1/2]], b=[1]
    # Z = 2*(3/2) + (1/2)*4*(1/2) + 1 = 3 + 1 + 1 = 5
    # diff = 5 - 2 = 3, L = 3^2 = 9, dL/dZ = 2*3 = 6
    # dL/dW = 6*2 = 12, dL/dQ = 6*(1/2)*4 = 12, dL/db = 6
    hand = evaluate_exact([["2"]], [["2"]], [["3/2"]], [["1/2"]], ["1"])
    assert hand.z == ((Fraction(5),),)
    assert hand.loss == Fraction(9)
    assert hand.grad_w == ((Fraction(12),),)
    assert hand.grad_q == ((Fraction(12),),)
    assert hand.grad_b == (Fraction(6),)
    cases += 1

    # 2. Verify all checked-in fixtures: fingerprint, exact values, exact algebraic central diff, and fault separation
    for fix in doc["fixtures"]:
        body = {k: v for k, v in fix.items() if k != "fixtureSha256"}
        assert fix["fixtureSha256"] == fixture_fingerprint(body), fix["id"]
        cases += 1

        X, Y = fix["inputs"]["X"], fix["inputs"]["Y"]
        W, Q, b = fix["params"]["W"], fix["params"]["Q"], fix["params"]["b"]
        ev = evaluate_exact(X, Y, W, Q, b)
        exp = fix["expected"]

        assert [[frac_str(v) for v in row] for row in ev.z] == exp["Z"], fix["id"]
        assert frac_str(ev.loss) == exp["loss"], fix["id"]
        assert [[frac_str(v) for v in row] for row in ev.grad_w] == exp["gradW"], fix["id"]
        assert [[frac_str(v) for v in row] for row in ev.grad_q] == exp["gradQ"], fix["id"]
        assert [frac_str(v) for v in ev.grad_b] == exp["gradB"], fix["id"]
        cases += 1

        # Exact rational central difference must match analytical derivative with ZERO error
        exact_grads = flatten_grads(ev)
        cd_grads = independent_exact_difference_quotient(X, Y, W, Q, b, Fraction(1, 7))
        assert exact_grads == cd_grads, f"exact central diff mismatch for {fix['id']}"
        cases += 1

        # Injected wrong sign must differ from exact gradients
        wrong_sign = inject_wrong_sign_grad(ev)
        assert wrong_sign != exact_grads, f"wrong sign undetected on {fix['id']}"
        cases += 1

        # Injected missing reduction scale must differ when N*K > 1
        n, k = len(X), len(b)
        if n * k > 1:
            unscaled = inject_missing_reduction_scale_grad(ev, n, k)
            assert unscaled != exact_grads, f"missing scale undetected on {fix['id']}"
            cases += 1

        # Injected transposed W indexing must differ when W has >= 2 distinct entries
        if len(W) * len(W[0]) > 1:
            transposed = inject_transposed_w_grad(ev)
            assert transposed != exact_grads, f"transposed W undetected on {fix['id']}"
            cases += 1

    # 3. Shape mismatch and resource-bound rejections
    for label, call in (
        ("y_row_mismatch", lambda: evaluate_exact([["1"], ["2"]], [["1"]], [["1"]], [["0"]], ["0"])),
        ("w_dim_mismatch", lambda: evaluate_exact([["1", "2"]], [["1"]], [["1"]], [["0"], ["0"]], ["0"])),
        ("q_dim_mismatch", lambda: evaluate_exact([["1", "2"]], [["1"]], [["1"], ["1"]], [["0"]], ["0"])),
        ("ragged_matrix", lambda: evaluate_exact([["1", "2"], ["3"]], [["1"], ["2"]], [["1"], ["1"]], [["0"], ["0"]], ["0"])),
        (
            "batch_bound_exceeded",
            lambda: evaluate_exact([["1"]] * (MAX_BATCH + 1), [["1"]] * (MAX_BATCH + 1), [["1"]], [["0"]], ["0"]),
        ),
        (
            "dim_bound_exceeded",
            lambda: evaluate_exact([["1"] * (MAX_IN_DIM + 1)], [["1"]], [["1"]] * (MAX_IN_DIM + 1), [["0"]] * (MAX_IN_DIM + 1), ["0"]),
        ),
        ("bool_rejected", lambda: to_frac(True)),
    ):
        try:
            call()
        except OracleBoundError:
            cases += 1
        else:
            raise AssertionError(f"oracle unexpectedly accepted invalid input: {label}")

    assert cases > 0
    print("Model independent oracle: exact rational forward/gradients, central-diff identity, faults and bounds passed")
    print(f"L001_CASES={cases}")


if __name__ == "__main__":
    main()
