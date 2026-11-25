# Decision 0073: `std.math` Pure IEEE-754 `F64` Primitives

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Status

Implemented and verified locally on Linux x86-64 GCC 13 (`tests/std_math.sh`, suite 101).

## Context

L001 supports `F64` arithmetic and `std.num` parsing/formatting, as well as
`Tensor` math internally, but pure L001 code had no access to standard scalar
mathematical functions (`sqrt`, `exp`, `ln`, `cos`, `sin`, `pow`, `abs`, `min`,
`max`, `floor`, `ceil`, `is_finite`) for learning-rate schedules, numerical
algorithms, or scientific computing without C-FFI.

## Decision

Add twelve pure, zero-allocation, zero-trap IEEE-754 `F64` operations under
`std.math` (`MirOpKind::Math`, requiring no `!{io}` effect):

- Unary `F64 -> F64`: `sqrt`, `exp`, `ln` (natural logarithm), `cos`, `sin`,
  `abs` (`fabs`), `floor`, `ceil`.
- Binary `(F64, F64) -> F64`: `pow`, `min` (`fmin`), `max` (`fmax`).
- Predicate `F64 -> Bool`: `is_finite` (`isfinite`).

Driver linking automatically appends `-lm` on POSIX toolchains whenever a
program contains `MirOpKind::Math` (matching `Tensor` and `Json`).

## Consequences

- `inspect cost` classifies all `std.math.*` operations as zero-allocation and
  zero-mutation.
- `examples/tiny_transformer/` uses `std.math.cos` directly for a pure-L001
  cosine annealing learning-rate schedule during AdamW training.
- Capability `std_math_f64_primitives` is published in lockstep across
  `compiler/capabilities.hpp`, `schemas/capabilities-v1.json`, and
  `docs/feature-map.json`.
