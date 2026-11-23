#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Bounded exact rational arithmetic and derivative oracle (l001-p10-independent-oracle).

Uses Python stdlib `fractions.Fraction` exclusively so all reference values and
analytical derivatives are exact rational numbers—independent of floating-point
rounding, C/C++ integer overflow, or any ML framework's autodiff engine.

Strict resource bounds (`MAX_BATCH`, `MAX_IN_DIM`, `MAX_OUT_DIM`) keep oracle
evaluation deterministic and tiny. These are backend-neutral oracle unit fixtures,
never real-backend training or model qualification.
"""

from dataclasses import dataclass
from fractions import Fraction
import hashlib
import json

MAX_BATCH = 8
MAX_IN_DIM = 8
MAX_OUT_DIM = 4


class OracleBoundError(ValueError):
    """Raised when inputs violate shape or bounded-resource constraints."""


def to_frac(val) -> Fraction:
    if isinstance(val, Fraction):
        return val
    if isinstance(val, bool):
        raise OracleBoundError("boolean values are not valid rational numbers")
    if isinstance(val, (int, str)):
        return Fraction(val)
    raise OracleBoundError(f"unsupported rational literal type: {type(val).__name__}")


def frac_str(f: Fraction) -> str:
    return f"{f.numerator}/{f.denominator}" if f.denominator != 1 else str(f.numerator)


def _check_matrix(mat, name: str, max_rows: int, max_cols: int) -> list[list[Fraction]]:
    if not isinstance(mat, list) or not (1 <= len(mat) <= max_rows):
        raise OracleBoundError(f"{name} row count out of bounds [1..{max_rows}]")
    cols = None
    out: list[list[Fraction]] = []
    for r_idx, row in enumerate(mat):
        if not isinstance(row, list) or not (1 <= len(row) <= max_cols):
            raise OracleBoundError(f"{name}[{r_idx}] col count out of bounds [1..{max_cols}]")
        if cols is None:
            cols = len(row)
        elif len(row) != cols:
            raise OracleBoundError(f"{name} is ragged at row {r_idx}")
        out.append([to_frac(v) for v in row])
    return out


def _check_vector(vec, name: str, max_len: int) -> list[Fraction]:
    if not isinstance(vec, list) or not (1 <= len(vec) <= max_len):
        raise OracleBoundError(f"{name} length out of bounds [1..{max_len}]")
    return [to_frac(v) for v in vec]


@dataclass(frozen=True)
class PolynomialEval:
    """Exact rational forward predictions, squared-error loss, and analytical gradients.

    Objective for batch size N, input dim D, output dim K:
      Z[i][k] = sum_j (X[i][j] * W[j][k] + (1/2) * (X[i][j]^2) * Q[j][k]) + b[k]
      L       = (1 / (N * K)) * sum_i sum_k (Z[i][k] - Y[i][k])^2

    Exact partial derivatives:
      dL/dZ[i][k] = (2 / (N * K)) * (Z[i][k] - Y[i][k])
      dL/dW[j][k] = sum_i dL/dZ[i][k] * X[i][j]
      dL/dQ[j][k] = sum_i dL/dZ[i][k] * (1/2) * (X[i][j]^2)
      dL/db[k]    = sum_i dL/dZ[i][k]
    """

    z: tuple[tuple[Fraction, ...], ...]
    loss: Fraction
    grad_w: tuple[tuple[Fraction, ...], ...]
    grad_q: tuple[tuple[Fraction, ...], ...]
    grad_b: tuple[Fraction, ...]


def evaluate_exact(x_raw, y_raw, w_raw, q_raw, b_raw) -> PolynomialEval:
    """Evaluate exact forward pass and manually derived gradients in Q (rationals)."""
    X = _check_matrix(x_raw, "X", MAX_BATCH, MAX_IN_DIM)
    Y = _check_matrix(y_raw, "Y", MAX_BATCH, MAX_OUT_DIM)
    W = _check_matrix(w_raw, "W", MAX_IN_DIM, MAX_OUT_DIM)
    Q = _check_matrix(q_raw, "Q", MAX_IN_DIM, MAX_OUT_DIM)
    b = _check_vector(b_raw, "b", MAX_OUT_DIM)

    n = len(X)
    d = len(X[0])
    k = len(b)

    if len(Y) != n or len(Y[0]) != k:
        raise OracleBoundError(f"Y shape ({len(Y)},{len(Y[0])}) != expected ({n},{k})")
    if len(W) != d or len(W[0]) != k:
        raise OracleBoundError(f"W shape ({len(W)},{len(W[0])}) != expected ({d},{k})")
    if len(Q) != d or len(Q[0]) != k:
        raise OracleBoundError(f"Q shape ({len(Q)},{len(Q[0])}) != expected ({d},{k})")

    half = Fraction(1, 2)
    z: list[list[Fraction]] = []
    for i in range(n):
        row = []
        for col in range(k):
            acc = b[col]
            for j in range(d):
                xj = X[i][j]
                acc += xj * W[j][col] + half * (xj * xj) * Q[j][col]
            row.append(acc)
        z.append(row)

    scale = Fraction(1, n * k)
    sq_sum = Fraction(0)
    dz: list[list[Fraction]] = []
    for i in range(n):
        drow = []
        for col in range(k):
            diff = z[i][col] - Y[i][col]
            sq_sum += diff * diff
            drow.append(Fraction(2) * scale * diff)
        dz.append(drow)
    loss = scale * sq_sum

    grad_w = [[Fraction(0) for _ in range(k)] for _ in range(d)]
    grad_q = [[Fraction(0) for _ in range(k)] for _ in range(d)]
    grad_b = [Fraction(0) for _ in range(k)]

    for i in range(n):
        for col in range(k):
            g = dz[i][col]
            grad_b[col] += g
            for j in range(d):
                xj = X[i][j]
                grad_w[j][col] += g * xj
                grad_q[j][col] += g * half * (xj * xj)

    return PolynomialEval(
        z=tuple(tuple(r) for r in z),
        loss=loss,
        grad_w=tuple(tuple(r) for r in grad_w),
        grad_q=tuple(tuple(r) for r in grad_q),
        grad_b=tuple(grad_b),
    )


def flatten_params(w_raw, q_raw, b_raw) -> tuple[list[str], list[Fraction]]:
    """Flatten parameters into deterministic named coordinates."""
    W = _check_matrix(w_raw, "W", MAX_IN_DIM, MAX_OUT_DIM)
    Q = _check_matrix(q_raw, "Q", MAX_IN_DIM, MAX_OUT_DIM)
    b = _check_vector(b_raw, "b", MAX_OUT_DIM)
    d, k = len(W), len(b)
    if len(Q) != d or len(Q[0]) != k or len(W[0]) != k:
        raise OracleBoundError("inconsistent W/Q/b parameter shapes")

    names: list[str] = []
    vals: list[Fraction] = []
    for j in range(d):
        for col in range(k):
            names.append(f"W[{j},{col}]")
            vals.append(W[j][col])
    for j in range(d):
        for col in range(k):
            names.append(f"Q[{j},{col}]")
            vals.append(Q[j][col])
    for col in range(k):
        names.append(f"b[{col}]")
        vals.append(b[col])
    return names, vals


def flatten_grads(result: PolynomialEval) -> list[Fraction]:
    grads: list[Fraction] = []
    for row in result.grad_w:
        grads.extend(row)
    for row in result.grad_q:
        grads.extend(row)
    grads.extend(result.grad_b)
    return grads


def unflatten_params(vals: list[Fraction], d: int, k: int) -> tuple[list[list[Fraction]], list[list[Fraction]], list[Fraction]]:
    expected = 2 * d * k + k
    if len(vals) != expected:
        raise OracleBoundError(f"flat param length {len(vals)} != expected {expected}")
    pos = 0
    W = []
    for _ in range(d):
        W.append(list(vals[pos : pos + k]))
        pos += k
    Q = []
    for _ in range(d):
        Q.append(list(vals[pos : pos + k]))
        pos += k
    b = list(vals[pos : pos + k])
    return W, Q, b


# --- Explicit fault injectors for negative unit verification ---

def inject_wrong_sign_grad(result: PolynomialEval) -> list[Fraction]:
    return [-g for g in flatten_grads(result)]


def inject_missing_reduction_scale_grad(result: PolynomialEval, n: int, k: int) -> list[Fraction]:
    factor = Fraction(n * k)
    return [g * factor for g in flatten_grads(result)]


def inject_transposed_w_grad(result: PolynomialEval) -> list[Fraction]:
    """Swap W gradient indexing (j,k) -> (k,j) on square W, or reverse row-major layout."""
    d = len(result.grad_w)
    k = len(result.grad_w[0])
    transposed = []
    if d == k:
        for j in range(d):
            for col in range(k):
                transposed.append(result.grad_w[col][j])
    else:
        for col in range(k):
            for j in range(d):
                transposed.append(result.grad_w[j][col])
    rest = []
    for row in result.grad_q:
        rest.extend(row)
    rest.extend(result.grad_b)
    return transposed + rest


def fixture_fingerprint(fixture_obj: dict) -> str:
    canonical = json.dumps(fixture_obj, sort_keys=True, separators=(",", ":")).encode("utf-8")
    return hashlib.sha256(canonical).hexdigest()
