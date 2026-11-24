#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Independent Python central finite-difference oracle & AdamW verifier for M08."""

import math
import sys

IDS = [2, 0, 2, 1]
EMB = [
    0.25, -0.40, 0.65, -0.15,
    -0.30, 0.55, -0.20, 0.45,
    0.70, -0.10, -0.50, 0.35,
    -0.60, 0.20, 0.40, -0.35,
]
GAMMA = [1.10, 0.85, 1.25, 0.95]
BETA = [0.05, -0.10, 0.15, -0.05]
WQ = [
    0.30, -0.20, 0.15, 0.40,
    -0.25, 0.35, -0.10, 0.20,
    0.10, 0.45, -0.30, -0.15,
    -0.40, 0.15, 0.25, 0.30,
]
WK = [
    -0.15, 0.40, -0.25, 0.20,
    0.35, -0.10, 0.30, -0.20,
    0.25, -0.35, 0.15, 0.45,
    -0.20, 0.25, 0.40, -0.30,
]
WV = [
    0.40, 0.10, -0.30, 0.25,
    -0.15, 0.30, 0.20, -0.40,
    0.20, -0.25, 0.45, 0.15,
    0.30, -0.20, -0.10, 0.35,
]
WFF = [
    0.35, -0.20, 0.45,
    -0.30, 0.40, -0.15,
    0.25, 0.15, -0.35,
    -0.10, -0.45, 0.30,
]
BFF = [0.10, -0.15, 0.20]
TARGETS = [
    1.0, 0.0, 0.0,
    0.0, 1.0, 0.0,
    0.0, 0.0, 1.0,
    0.0, 1.0, 0.0,
]


def matmul(a, b, m, k, n):
    out = [0.0] * (m * n)
    for i in range(m):
        for p in range(k):
            av = a[i * k + p]
            for j in range(n):
                out[i * n + j] += av * b[p * n + j]
    return out


def transpose(a, r, c):
    out = [0.0] * (r * c)
    for i in range(r):
        for j in range(c):
            out[j * r + i] = a[i * c + j]
    return out


def layer_norm(x, gamma, beta, r, c, eps=1e-5):
    out = [0.0] * (r * c)
    for i in range(r):
        row = x[i * c : (i + 1) * c]
        mu = sum(row) / c
        var = sum((v - mu) ** 2 for v in row) / c
        inv = 1.0 / math.sqrt(var + eps)
        for j in range(c):
            out[i * c + j] = (row[j] - mu) * inv * gamma[j] + beta[j]
    return out


def softmax(x, r, c):
    out = [0.0] * (r * c)
    for i in range(r):
        row = x[i * c : (i + 1) * c]
        mx = max(row)
        exps = [math.exp(v - mx) for v in row]
        s = sum(exps)
        for j in range(c):
            out[i * c + j] = exps[j] / s
    return out


def gelu(x):
    k = math.sqrt(2.0 / math.pi)
    c = 0.044715
    return [0.5 * v * (1.0 + math.tanh(k * (v + c * v * v * v))) for v in x]


def softmax_ce_loss(logits, targets, b, c):
    total = 0.0
    for i in range(b):
        row = logits[i * c : (i + 1) * c]
        tgt = targets[i * c : (i + 1) * c]
        mx = max(row)
        log_z = mx + math.log(sum(math.exp(v - mx) for v in row))
        for j in range(c):
            total -= tgt[j] * (row[j] - log_z)
    return total / b


def forward(params):
    emb, gamma, beta, wq, wk, wv, wff, bff = params
    x0 = []
    for idx in IDS:
        x0.extend(emb[idx * 4 : (idx + 1) * 4])
    xn = layer_norm(x0, gamma, beta, 4, 4, 1e-5)
    q = matmul(xn, wq, 4, 4, 4)
    k = matmul(xn, wk, 4, 4, 4)
    v = matmul(xn, wv, 4, 4, 4)
    kt = transpose(k, 4, 4)
    scores = [s * 0.5 for s in matmul(q, kt, 4, 4, 4)]
    probs = softmax(scores, 4, 4)
    ctx = matmul(probs, v, 4, 4, 4)
    res = [a + b for a, b in zip(x0, ctx)]
    ff_lin = matmul(res, wff, 4, 4, 3)
    ff_bias = [ff_lin[r * 3 + c] + bff[c] for r in range(4) for c in range(3)]
    logits = gelu(ff_bias)
    return softmax_ce_loss(logits, TARGETS, 4, 3)


def central_fd_grads(base_params, h=1e-6):
    grads = []
    for p_idx, arr in enumerate(base_params):
        g = []
        for i in range(len(arr)):
            p_plus = [list(a) for a in base_params]
            p_minus = [list(a) for a in base_params]
            p_plus[p_idx][i] += h
            p_minus[p_idx][i] -= h
            g.append((forward(p_plus) - forward(p_minus)) / (2.0 * h))
        grads.append(g)
    return grads


def adamw_reference():
    p = [1.5, -2.0, 0.5]
    m = [0.0, 0.0, 0.0]
    v = [0.0, 0.0, 0.0]
    t = [0.25, 0.5, -1.0]
    lr, b1, b2, eps, wd = 0.05, 0.9, 0.999, 1e-8, 0.01
    for step in range(1, 4):
        bc1 = 1.0 - b1 ** step
        bc2 = 1.0 - b2 ** step
        for i in range(3):
            g = (2.0 / 3.0) * (p[i] - t[i])
            m[i] = b1 * m[i] + (1.0 - b1) * g
            v[i] = b2 * v[i] + (1.0 - b2) * g * g
            p[i] = p[i] * (1.0 - lr * wd) - lr * ((m[i] / bc1) / (math.sqrt(v[i] / bc2) + eps))
    return p, m, v


def assert_close(label, actual, expected, rtol, atol):
    assert len(actual) == len(expected), f"{label}: len {len(actual)} != {len(expected)}"
    for i, (a, e) in enumerate(zip(actual, expected)):
        assert math.isfinite(a), f"{label}[{i}] not finite: {a}"
        diff = abs(a - e)
        limit = atol + rtol * abs(e)
        assert diff <= limit, f"{label}[{i}]: actual={a} expected={e} diff={diff} limit={limit}"


def main():
    parsed = {}
    for line in sys.stdin.read().strip().splitlines():
        k, v = line.split("=", 1)
        parsed[k] = [float(x) for x in v.split(",")]

    base = [EMB, GAMMA, BETA, WQ, WK, WV, WFF, BFF]
    names = ["EMB", "GAMMA", "BETA", "WQ", "WK", "WV", "WFF", "BFF"]
    ref_loss = forward(base)
    ref_grads = central_fd_grads(base, h=1e-6)

    assert_close("F64_LOSS", parsed["F64_LOSS"], [ref_loss], rtol=1e-7, atol=1e-9)
    assert_close("F32_LOSS", parsed["F32_LOSS"], [ref_loss], rtol=1e-4, atol=1e-5)

    for name, ref_g in zip(names, ref_grads):
        assert_close(f"F64_G_{name}", parsed[f"F64_G_{name}"], ref_g, rtol=1e-5, atol=1e-7)
        assert_close(f"F32_G_{name}", parsed[f"F32_G_{name}"], ref_g, rtol=2e-2, atol=1e-3)

    # Confirm repeated token ID=2 accumulated gradients and unused token ID=3 stayed 0.
    assert parsed["F64_G_EMB"][12:16] == [0.0, 0.0, 0.0, 0.0], parsed["F64_G_EMB"][12:16]
    assert parsed["F32_G_EMB"][12:16] == [0.0, 0.0, 0.0, 0.0], parsed["F32_G_EMB"][12:16]

    ref_p, ref_m, ref_v = adamw_reference()
    assert_close("ADAMW_F64_P", parsed["ADAMW_F64_P"], ref_p, rtol=1e-11, atol=1e-12)
    assert_close("ADAMW_F64_M", parsed["ADAMW_F64_M"], ref_m, rtol=1e-11, atol=1e-12)
    assert_close("ADAMW_F64_V", parsed["ADAMW_F64_V"], ref_v, rtol=1e-11, atol=1e-12)
    assert_close("ADAMW_F32_P", parsed["ADAMW_F32_P"], ref_p, rtol=1e-5, atol=1e-5)
    assert_close("ADAMW_F32_M", parsed["ADAMW_F32_M"], ref_m, rtol=1e-5, atol=1e-5)
    assert_close("ADAMW_F32_V", parsed["ADAMW_F32_V"], ref_v, rtol=1e-5, atol=1e-5)

    print("M08_FD_AND_ADAMW_ORACLE_PASSED")


if __name__ == "__main__":
    main()
