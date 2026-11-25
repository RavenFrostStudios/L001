#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Independent Python central finite-difference oracle for M09 shape/partition ops."""

import math
import sys

X = [
    0.30, -0.50, 0.20, 0.80,
    -0.40, 0.60, -0.10, 0.25,
    0.55, 0.15, -0.70, -0.35,
]
W = [
    0.25, -0.35, 0.45, 0.15,
    -0.20, 0.50, -0.30, 0.40,
]


def slice_cols(a, r, c, start, width):
    out = []
    for i in range(r):
        out.extend(a[i * c + start : i * c + start + width])
    return out


def concat_cols(a, b, r, c1, c2):
    out = []
    for i in range(r):
        out.extend(a[i * c1 : (i + 1) * c1])
        out.extend(b[i * c2 : (i + 1) * c2])
    return out


def transpose(a, r, c):
    out = [0.0] * (r * c)
    for i in range(r):
        for j in range(c):
            out[j * r + i] = a[i * c + j]
    return out


def matmul(a, b, m, k, n):
    out = [0.0] * (m * n)
    for i in range(m):
        for p in range(k):
            av = a[i * k + p]
            for j in range(n):
                out[i * n + j] += av * b[p * n + j]
    return out


def softmax(a, r, c):
    out = [0.0] * (r * c)
    for i in range(r):
        row = a[i * c : (i + 1) * c]
        mx = max(row)
        exps = [math.exp(v - mx) for v in row]
        s = sum(exps)
        for j in range(c):
            out[i * c + j] = exps[j] / s
    return out


def forward(x, w):
    q0 = slice_cols(x, 3, 4, 0, 2)
    q1 = slice_cols(x, 3, 4, 2, 2)
    s0 = matmul(q0, transpose(q0, 3, 2), 3, 2, 3)
    s1 = matmul(q1, transpose(q1, 3, 2), 3, 2, 3)
    h0 = matmul(softmax(s0, 3, 3), q0, 3, 3, 2)
    h1 = matmul(softmax(s1, 3, 3), q1, 3, 3, 2)
    cat = concat_cols(h0, h1, 3, 2, 2)
    # reshape cat (3,4) -> (4,3), reshape w (2,4) -> (4,2), transpose -> (2,4)
    wt = transpose(w, 4, 2)
    out = matmul(wt, cat, 2, 4, 3)
    return sum(out) / len(out)


def fd(arr_idx, h=1e-6):
    base = [list(X), list(W)]
    g = []
    for i in range(len(base[arr_idx])):
        p = [list(a) for a in base]
        m = [list(a) for a in base]
        p[arr_idx][i] += h
        m[arr_idx][i] -= h
        g.append((forward(p[0], p[1]) - forward(m[0], m[1])) / (2.0 * h))
    return g


def assert_close(label, actual, expected, rtol, atol):
    assert len(actual) == len(expected), (label, len(actual), len(expected))
    for i, (a, e) in enumerate(zip(actual, expected)):
        assert math.isfinite(a), (label, i, a)
        diff = abs(a - e)
        limit = atol + rtol * abs(e)
        assert diff <= limit, (label, i, a, e, diff, limit)


def main():
    parsed = {}
    for line in sys.stdin.read().strip().splitlines():
        k, v = line.split("=", 1)
        parsed[k] = [float(x) for x in v.split(",")]

    ref_loss = forward(X, W)
    ref_gx = fd(0)
    ref_gw = fd(1)

    assert_close("F64_LOSS", parsed["F64_LOSS"], [ref_loss], 1e-7, 1e-9)
    assert_close("F32_LOSS", parsed["F32_LOSS"], [ref_loss], 1e-4, 1e-5)
    assert_close("F64_GX", parsed["F64_GX"], ref_gx, 1e-5, 1e-7)
    assert_close("F64_GW", parsed["F64_GW"], ref_gw, 1e-5, 1e-7)
    assert_close("F32_GX", parsed["F32_GX"], ref_gx, 2e-2, 1e-3)
    assert_close("F32_GW", parsed["F32_GW"], ref_gw, 2e-2, 1e-3)
    print("M09_SHAPE_OPS_FD_ORACLE_PASSED")


if __name__ == "__main__":
    main()
