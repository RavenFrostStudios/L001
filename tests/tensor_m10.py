#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Independent Python verifier for M10 grad_norm and clip_grad_norm."""

import math
import sys


def assert_close(label, actual, expected, tol):
    assert len(actual) == len(expected), (label, actual, expected)
    for i, (a, e) in enumerate(zip(actual, expected)):
        assert math.isfinite(a), (label, i, a)
        assert abs(a - e) <= tol, (label, i, a, e, abs(a - e), tol)


def main():
    parsed = {}
    for line in sys.stdin.read().strip().splitlines():
        k, v = line.split("=", 1)
        parsed[k] = [float(x) for x in v.split(",")]

    # F64: grad = [3, 4], norm = 5.0; clip(10.0) no-op; clip(2.0) -> [1.2, 1.6], post-norm = 2.0
    assert_close("F64_NORMS", parsed["F64_NORMS"], [5.0, 5.0, 5.0, 2.0], 1e-12)
    assert_close("F64_G_NOOP", parsed["F64_G_NOOP"], [3.0, 4.0], 1e-12)
    assert_close("F64_G_AFTER", parsed["F64_G_AFTER"], [1.2, 1.6], 1e-12)

    # F32: grad = [2, -3, 6], norm = 7.0; clip(3.5) -> [1.0, -1.5, 3.0], post-norm = 3.5
    assert_close("F32_NORMS", parsed["F32_NORMS"], [7.0, 7.0, 3.5], 1e-5)
    assert_close("F32_G_AFTER", parsed["F32_G_AFTER"], [1.0, -1.5, 3.0], 1e-5)
    print("M10_GRAD_CLIP_ORACLE_PASSED")


if __name__ == "__main__":
    main()
