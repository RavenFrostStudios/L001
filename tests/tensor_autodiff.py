#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Independent Python reference oracle & central finite-difference verifier for M02-M03."""

import math
import sys

# Predeclared C04 tolerances (ADR 0061)
F64_EPS = 1e-6
F64_RTOL = 1e-5
F64_ATOL = 1e-7
F32_RTOL = 1e-2
F32_ATOL = 1e-4


def close(actual: float, expected: float, rtol: float, atol: float) -> bool:
    return math.isfinite(actual) and abs(actual - expected) <= atol + rtol * abs(expected)


def check_vec(name: str, actual: list[float], expected: list[float], rtol: float, atol: float) -> None:
    if len(actual) != len(expected):
        raise AssertionError(f"{name}: length mismatch {len(actual)} != {len(expected)}")
    for idx, (a, e) in enumerate(zip(actual, expected)):
        if not close(a, e, rtol, atol):
            raise AssertionError(f"{name}[{idx}]: actual={a!r} expected={e!r} (diff={abs(a-e):.3e})")


def matmul(a: list[float], ar: int, ac: int, b: list[float], bc: int) -> list[float]:
    out = [0.0] * (ar * bc)
    for r in range(ar):
        for k in range(ac):
            av = a[r * ac + k]
            for c in range(bc):
                out[r * bc + c] += av * b[k * bc + c]
    return out


def add_bias(x: list[float], rows: int, cols: int, bias: list[float]) -> list[float]:
    return [x[r * cols + c] + bias[c] for r in range(rows) for c in range(cols)]


def mse_forward(w1: list[float], b1: list[float], w2: list[float], b2: list[float]) -> float:
    x = [0.5, -0.3, 0.8, -0.4, 0.7, 0.2]
    tgt = [0.8, -0.2, -0.5, 0.6]
    z1 = add_bias(matmul(x, 2, 3, w1, 2), 2, 2, b1)
    h1 = [math.tanh(v) for v in z1]
    out = add_bias(matmul(h1, 2, 2, w2, 2), 2, 2, b2)
    return sum((o - t) ** 2 for o, t in zip(out, tgt)) / len(out)


def ce_forward(w_ce: list[float], b_ce: list[float]) -> float:
    x = [0.6, 0.4, -0.2, 0.9]
    y = [1.0, 0.0, 0.0, 0.0, 0.0, 1.0]
    pre = add_bias(matmul(x, 2, 2, w_ce, 3), 2, 3, b_ce)
    act = [v if v > 0.0 else 0.0 for v in pre]
    total = 0.0
    for r in range(2):
        row = act[r * 3 : (r + 1) * 3]
        tgt = y[r * 3 : (r + 1) * 3]
        mx = max(row)
        log_z = mx + math.log(sum(math.exp(v - mx) for v in row))
        total -= sum(t * (v - log_z) for t, v in zip(tgt, row))
    return total / 2.0


def dag_forward(a: list[float], b: list[float]) -> float:
    vals = [(ai * ai - bi) * 2.5 + ai for ai, bi in zip(a, b)]
    return sum(vals) / len(vals)


def central_fd(fn, vec: list[float], eps: float = F64_EPS) -> list[float]:
    grad = []
    for i in range(len(vec)):
        plus = list(vec)
        minus = list(vec)
        plus[i] += eps
        minus[i] -= eps
        grad.append((fn(plus) - fn(minus)) / (2.0 * eps))
    return grad


def parse_output(text: str) -> dict[str, list[float]]:
    parsed: dict[str, list[float]] = {}
    for line in text.strip().splitlines():
        key, raw = line.split("=", 1)
        parsed[key] = [float(x) for x in raw.split(",")]
    return parsed


def main() -> int:
    data = parse_output(sys.stdin.read())
    cases = 0

    # 1. F64 2-layer Tanh + MSE forward & central FD gradients
    w1 = [0.2, -0.4, 0.6, 0.1, -0.3, 0.5]
    b1 = [0.1, -0.2]
    w2 = [0.3, -0.5, 0.4, 0.2]
    b2 = [-0.1, 0.25]
    ref_mse = mse_forward(w1, b1, w2, b2)
    ref_gw1 = central_fd(lambda v: mse_forward(v, b1, w2, b2), w1)
    ref_gb1 = central_fd(lambda v: mse_forward(w1, v, w2, b2), b1)
    ref_gw2 = central_fd(lambda v: mse_forward(w1, b1, v, b2), w2)
    ref_gb2 = central_fd(lambda v: mse_forward(w1, b1, w2, v), b2)
    check_vec("MSE_LOSS", data["MSE_LOSS"], [ref_mse], F64_RTOL, F64_ATOL)
    check_vec("MSE_GW1", data["MSE_GW1"], ref_gw1, F64_RTOL, F64_ATOL)
    check_vec("MSE_GB1", data["MSE_GB1"], ref_gb1, F64_RTOL, F64_ATOL)
    check_vec("MSE_GW2", data["MSE_GW2"], ref_gw2, F64_RTOL, F64_ATOL)
    check_vec("MSE_GB2", data["MSE_GB2"], ref_gb2, F64_RTOL, F64_ATOL)
    cases += 5

    # 2. F64 ReLU + Softmax Cross-Entropy forward & central FD gradients
    w_ce = [0.5, 0.3, -0.4, 0.7, 0.2, 0.6]
    b_ce = [0.4, 0.3, 0.2]
    ref_ce = ce_forward(w_ce, b_ce)
    ref_gwce = central_fd(lambda v: ce_forward(v, b_ce), w_ce)
    ref_gbce = central_fd(lambda v: ce_forward(w_ce, v), b_ce)
    check_vec("CE_LOSS", data["CE_LOSS"], [ref_ce], F64_RTOL, F64_ATOL)
    check_vec("CE_GW", data["CE_GW"], ref_gwce, F64_RTOL, F64_ATOL)
    check_vec("CE_GB", data["CE_GB"], ref_gbce, F64_RTOL, F64_ATOL)
    cases += 3

    # 3. Diamond DAG forward & central FD gradients
    a = [1.5, -2.0, 0.5]
    b = [0.25, 0.75, -1.0]
    ref_dag = dag_forward(a, b)
    ref_ga = central_fd(lambda v: dag_forward(v, b), a)
    ref_gb = central_fd(lambda v: dag_forward(a, v), b)
    check_vec("DAG_LOSS", data["DAG_LOSS"], [ref_dag], F64_RTOL, F64_ATOL)
    check_vec("DAG_GA", data["DAG_GA"], ref_ga, F64_RTOL, F64_ATOL)
    check_vec("DAG_GB", data["DAG_GB"], ref_gb, F64_RTOL, F64_ATOL)
    cases += 3

    # 4. F32 forward/backward + SGD update smoke
    # x = [1.0, -0.5], w = [0.4, -0.6] -> p = 0.7, y = 1.0 -> loss = (0.7 - 1.0)^2 = 0.09
    # dL/dp = 2*(0.7 - 1.0) = -0.6 -> dL/dw = [-0.6, 0.3] -> w_after = [0.46, -0.63]
    check_vec("F32_LOSS", data["F32_LOSS"], [0.09], F32_RTOL, F32_ATOL)
    check_vec("F32_GW", data["F32_GW"], [-0.6, 0.3], F32_RTOL, F32_ATOL)
    check_vec("F32_AFTER", data["F32_AFTER"], [0.46, -0.63], F32_RTOL, F32_ATOL)
    cases += 3

    # 5. Negative gradient verification checks (must reject wrong-sign, transpose, scaling)
    wrong_sign = [-v for v in data["MSE_GW1"]]
    transposed = [data["MSE_GW1"][0], data["MSE_GW1"][2], data["MSE_GW1"][4],
                  data["MSE_GW1"][1], data["MSE_GW1"][3], data["MSE_GW1"][5]]
    bad_scale = [0.5 * v for v in data["MSE_GW1"]]
    for label, mutated in [("wrong_sign", wrong_sign), ("transposed", transposed), ("bad_scale", bad_scale)]:
        rejected = False
        try:
            check_vec(label, mutated, ref_gw1, F64_RTOL, F64_ATOL)
        except AssertionError:
            rejected = True
        if not rejected:
            raise AssertionError(f"negative check {label} unexpectedly passed")
        cases += 1

    print(f"ORACLE_CASES={cases}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
