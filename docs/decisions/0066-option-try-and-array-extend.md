# Decision 0066: `Option<T>` `?` Propagation and `std.array.extend`

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Context

Authoring `examples/jsonl_metrics/` revealed two concrete ergonomic bottlenecks
in pure-L001 application code:

1. Extracting multiple optional fields (`Option<Json>`, `Option<Text>`,
   `Option<I64>`) required deeply nested `match` statements because postfix `?`
   only accepted `Result<T, E>`.
2. Appending a chunk (`Array<U8>`) or slice into an accumulator `Array<T>`
   required manual element-by-element `while` + `std.array.push` loops instead
   of a single bulk reservation + copy/clone.

## Decision

1. **Postfix `?` for `Option<T>`** (`option_question_mark_propagation`):
   - In an `Option<U>`-returning function, `expr?` on `Option<T>` evaluates to
     `T` when `Some(v)` and returns `None` immediately when `None` (running the
     same reverse-order scope and in-flight temporary cleanup as `Result` `?`).
   - `Option` `?` in a non-`Option` function (including `Result`-returning
     functions) is rejected with `"postfix '?' requires an Option-returning function"`.
   - Owned `Option<T>` follows consuming move rules (rejecting borrowed
     extraction and marking local places moved).
2. **Bulk `std.array.extend(&mut dst, &src) -> Unit`** (`array_bulk_extend`):
   - Reserves `src.len` elements in one growth step, then copies Copy elements
     with `memcpy` or deep-clones cloneable owned elements into `dst`.
   - Rejects non-cloneable element types (`File`, `Tensor`, or aggregates
     containing them) at compile time, and rejects self-aliasing
     `std.array.extend(&mut a, &a)` via L001's root overlap check.

## Verification

Verified by `tests/option_try_and_extend.sh` (suite 94, debug/release,
ASan/UBSan `-O0`/`-O2` with leak detection, drop-order trace, formatter check,
and negative diagnostics) and by refactoring `examples/jsonl_metrics/`
(`tests/jsonl_metrics.sh`).
