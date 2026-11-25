# Decision 0072: M10 Gradient Norm Clipping and Pure-L001 Text Tokenizer Generation

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Status

Implemented and verified locally on Linux x86-64 GCC 13 (`tests/tensor_m10.sh`, suite 100).

## Context

With multi-head causal attention, AdamW, JSON checkpointing, and `std.text`
(`trim`, `split`) all in place, completing the end-to-end text-to-tokens-to-Transformer-to-text
pipeline requires two training-stability gradient operations and a pure-L001
tokenizer + prompt generation mode.

## Decision

1. **Two New Zero-Allocation Gradient Operations (`F64` & `F32`, pure C17)**:
   - `std.tensor.grad_norm(&t: &Tensor) -> Result<F64, TensorError>`:
     - Returns `TensorError.NoGradient` when `requires_grad` is false.
     - Computes exact L2 gradient norm `sqrt(sum_i grad[i]^2)` in `F64` (`0.0` if gradient buffer has not yet been allocated).
     - Zero allocation, zero mutation.
   - `std.tensor.clip_grad_norm(&mut t: &mut Tensor, max_norm: F64) -> Result<F64, TensorError>`:
     - Returns `TensorError.NoGradient` when `requires_grad` is false, or `TensorError.InvalidOperation` when `!(isfinite(max_norm) && max_norm > 0.0)`.
     - Computes pre-clip L2 norm in `F64`, scales gradients in-place by `max_norm / norm` when `norm > max_norm`, and returns `Ok(pre_clip_norm)`.
     - Classified by `inspect cost` as `mutation` without `allocation`.
2. **Pure-L001 Tokenizer & Autoregressive Prompt Generation (`examples/tiny_transformer/`)**:
   - Added `examples/tiny_transformer/src/tokenizer.l001` built directly on `std.text.trim`, `std.text.split`, `Array<Text>`, and `Map<Text, USize>` (zero C-FFI, zero Python).
   - Added `clip_all_grads` in `layers.l001` and warmup + decay LR scheduling in `main.l001`.
   - Added `tiny_transformer generate <ckpt_path> <prompt>` CLI mode to tokenize raw text prompts, run causal multi-head Transformer inference, and decode the predicted next token.

## Consequences

- Capability `tensor_grad_norm_and_clipping` is published in lockstep across `compiler/capabilities.hpp`, `schemas/capabilities-v1.json`, and `docs/feature-map.json`.
- Brings L001 to **100 registered test suites** in `tests/all.sh`.
