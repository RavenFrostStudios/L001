# Decision 0068: M08 Transformer Tensor Primitives and AdamW Optimizer

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Status

Implemented and verified locally on Linux x86-64 GCC 13 (`tests/tensor_m08.sh`, suite 96, plus pure-L001 multi-module `examples/tiny_transformer/`).

## Context

Milestones M02–M06 and M07a established an in-repo C17 CPU `Tensor` handle with
reverse-mode automatic differentiation, SHA-256 checkpoints, and an opt-in
`l001_tensor_ops` backend vtable (`cpu` / `simd` / `blas`). However, modern
sequence and Transformer models require six additional differentiable/optimizer
primitives beyond MLP layers and plain SGD:

1. `std.tensor.transpose(&a)` — 2D transpose (`(R, C) -> (C, R)`) for `Q @ K^T` attention scores.
2. `std.tensor.softmax(&a)` — numerically stable row-wise softmax with exact Jacobian-vector reverse pass for attention weights.
3. `std.tensor.gelu(&a)` — smooth tanh-approximation GELU activation (`0.5 * x * (1 + tanh(sqrt(2/pi) * (x + 0.044715 * x^3)))`) with exact analytical derivative.
4. `std.tensor.layer_norm(&x, &gamma, &beta, eps)` — row-wise LayerNorm with learnable `(1, C)` scale `gamma` and shift `beta`, validating finite `eps > 0`, and exact reverse-mode gradients with respect to `x`, `gamma`, and `beta`.
5. `std.tensor.embedding(&table, &ids)` — bounds-checked token embedding lookup (`table: (V, D)`, `ids: &Array<USize>` of length `T >= 1` -> `(T, D)`) with scatter-add reverse-mode gradient accumulation into `table`.
6. `std.tensor.adamw_step(&mut param, &mut m, &mut v, lr, beta1, beta2, eps, weight_decay, step)` — decoupled AdamW optimizer step operating in place on non-aliasing leaf tensors (`param` requiring grad, first moment `m`, second moment `v`) with double-precision bias correction (`step >= 1`).

## Decision

- Extend `l001_tensor_node` internally with a third parent pointer (`aux`) for ternary ops (`layer_norm`) and an owned `size_t *indices` buffer for `embedding` backward scatter-add, preserving iterative release and iterative post-order DFS topological traversal without recursion.
- Preserve `sizeof(l001_tensor) == 8 && _Alignof(l001_tensor) == 8` and `L001CKPT` v1 checkpoint compatibility unchanged.
- All new ops remain pure in-repo C17 + `<math.h>` (zero external runtime dependencies) and compose cleanly with both `--tensor-backend cpu` (golden oracle) and `--tensor-backend simd` (M07a cache-blocked matmul).
- Every new differentiable op MUST pass independent central finite-difference gradient verification in Python (`tests/tensor_m08.py`) in both `F64` and `F32`, plus closed-form Python reference verification for `adamw_step`, CPU vs SIMD differential checks on `examples/tiny_transformer`, and ASan/UBSan `-O0`/`-O2` leak/UB checks.

## Consequences

- L001 can now author, train with AdamW, and run zero-Python native inference on multi-module self-attention Transformer blocks (`embedding -> Q/K/V -> scaled dot-product attention -> residual + LayerNorm -> GELU FFN -> residual + LayerNorm -> LM head -> Softmax-CE`) without C-FFI or external ML runtimes.
- Capability `tensor_transformer_primitives_and_adamw` is exposed in lockstep across `compiler/capabilities.hpp`, `schemas/capabilities-v1.json`, and `docs/feature-map.json`.
