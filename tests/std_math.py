#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Independent Python math oracle for std.math F64 primitives."""

import math
import sys


def main():
    line = sys.stdin.read().strip()
    assert line.startswith("MATH_VALS="), line
    actual = [float(x) for x in line.split("=", 1)[1].split(",")]
    expected = [
        math.sqrt(2.0),
        math.exp(1.5),
        math.log(7.38905609893065),
        math.cos(1.0471975511965976),
        math.sin(0.5235987755982988),
        math.pow(2.5, 3.0),
        abs(-7.25),
        min(3.5, -1.25),
        max(3.5, -1.25),
        9.0,  # IEEE fmin(NaN, 9.0) == 9.0
        9.0,  # IEEE fmax(NaN, 9.0) == 9.0
        math.floor(-2.3),
        math.ceil(-2.3),
        0.1,
        0.055,
        0.01,
    ]
    assert len(actual) == len(expected), (len(actual), len(expected))
    for i, (a, e) in enumerate(zip(actual, expected)):
        assert math.isfinite(a), (i, a)
        assert abs(a - e) <= 1e-12, (i, a, e, abs(a - e))
    print("STD_MATH_ORACLE_PASSED")


if __name__ == "__main__":
    main()
