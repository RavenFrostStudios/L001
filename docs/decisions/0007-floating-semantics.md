# 0007: Floating-point semantics

Status: accepted for A08 on the Linux x86-64 GCC fallback path.

Decimal literals with a fractional part or exponent resolve to an expected
`F32`/`F64`, or default to `F64`. Overflowing literals and literals that round
from a nonzero value to zero are rejected. Typed F32/F64 values do not convert
implicitly to each other or to integers. `+`, `-`, `*`, `/`, and unary `-`
follow IEEE-754 behavior, including infinity, NaN, and signed zero. Floating
division by zero does not trap. `%` is not currently a floating operator.

Comparisons use IEEE ordering: `NaN == NaN` is false, `NaN != NaN` is true,
and all ordered comparisons with NaN are false. Positive and negative zero
compare equal while retaining distinct signs. The executable slice also
permits scalar integer comparisons and Bool equality. Comparison chains
remain syntax errors.

The provisional `std.num.to_<integer>_or_trap(value)` family accepts F32/F64
sources. It rejects NaN, infinity, and source values outside the real-valued
interval `[minimum, maximum + 1)` before casting. For unsigned destinations,
the lower bound is zero; negative fractions therefore trap. In-range finite
values truncate toward zero. This trapping API does not stand in for the
Result-returning `std.num.to_i32(value)` family added in
[decision 0029](0029-std-num.md).

Native C builds explicitly pass `-fno-fast-math`,
`-fno-unsafe-math-optimizations`, and `-ffp-contract=off` in both profiles.
Regression fixtures check defined results at `-O0` and `-O2`, including a
reassociation-sensitive expression and an FMA-sensitive expression. NaN
payloads and cross-platform transcendental results are not claimed.
