# Decision 0070: M09 Differentiable Tensor Shape/Partition Ops, Multi-Head Attention, and Pure-L001 JSON Checkpointing

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Status

Implemented and verified locally on Linux x86-64 GCC 13 (`tests/tensor_m09.sh`, suite 98).

## Context

Milestone M08 added `transpose`, `softmax`, `gelu`, `layer_norm`, `embedding`,
and `adamw_step`, enabling single-head causal self-attention in
`examples/tiny_transformer/`. True multi-head attention and flexible tensor
composition additionally require differentiable shape and column-partitioning
operations, and end-to-end model workflows benefit from zero-C-FFI checkpoint
serialization combining L001's `Tensor`, `std.json`, `std.fs`, `std.path`, and
`std.env` modules.

## Decision

1. **Three New Differentiable `std.tensor.*` Operations (`F64` & `F32`, pure C17)**:
   - `std.tensor.reshape(&a, rows, cols) -> Result<Tensor, TensorError>`:
     - Validates `rows > 0 && cols > 0 && rows <= SIZE_MAX / cols && rows * cols == a->count` (`TensorError.InvalidShape` otherwise).
     - Forward copies contiguous row-major elements into `(rows, cols)`; backward accumulates `dout` elementwise into `a->grad`.
   - `std.tensor.slice_cols(&a, start_col, width) -> Result<Tensor, TensorError>`:
     - Validates `width > 0 && start_col <= a->cols && width <= a->cols - start_col` (`TensorError.InvalidShape` otherwise).
     - Forward extracts columns `[start_col .. start_col + width)` across every row; backward scatter-adds `dout` back into `a->grad[:, start_col .. start_col + width)`.
   - `std.tensor.concat_cols(&a, &b) -> Result<Tensor, TensorError>`:
     - Validates matching dtype (`DtypeMismatch`), matching `rows` (`ShapeMismatch`), and column sum overflow (`InvalidShape`).
     - Forward concatenates `(R, C1)` and `(R, C2)` into `(R, C1 + C2)`; backward splits `dout` into `a->grad` and `b->grad`.
2. **ABI & Lifecycle Unchanged**:
   - `sizeof(l001_tensor) == 8 && _Alignof(l001_tensor) == 8` stays invariant; `l001_tensor_node` records `size_t slice_start` internally.
3. **Pure-L001 Multi-Head Transformer & JSON Checkpointing (`examples/tiny_transformer/`)**:
   - Upgraded `examples/tiny_transformer` to 2-head causal self-attention (`d_model = 8`, `n_heads = 2`, `d_head = 4`) via `slice_cols` and `concat_cols`.
   - Added pure-L001 JSON checkpoint save/reload (`examples/tiny_transformer/src/ckpt.l001`) using `std.json`, `std.fs`, `std.path`, and `std.env` (zero C-FFI, zero Python) with `train <ckpt>` and `infer <ckpt>` CLI modes and cross-backend (`cpu <-> simd`) verification.

## Consequences

- Capability `tensor_shape_partition_and_multihead_ops` is published in lockstep across `compiler/capabilities.hpp`, `schemas/capabilities-v1.json`, and `docs/feature-map.json`.
- Verified independently via central finite-difference Python oracle (`tests/tensor_m09.py`) in both `F64` and `F32`, cross-backend checkpoint round-trip, corrupt-checkpoint rejection, and ASan/UBSan `-O0`/`-O2`.
