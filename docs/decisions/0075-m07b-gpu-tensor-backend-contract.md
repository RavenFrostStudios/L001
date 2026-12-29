# Decision 0075: M07b Opt-In GPU Tensor Backend Contract & ABI Design

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Status

**Implemented (CUDA Driver API + Embedded PTX Backend); Vulkan/Metal Deferred.**
Implemented in `compiler/tensor_gpu_runtime.hpp` and `compiler/tensor_runtime.hpp`
(`--tensor-backend cuda`, `std.tensor.{gpu_available,is_gpu,to_gpu,to_cpu}`, and
`TensorError.{DeviceUnavailable,DeviceMismatch,DeviceExecutionFailed}`), and
verified live on an NVIDIA GeForce RTX 3080 (WSL2 `libcuda.so.1`, CUDA driver
13.5) across all 20 forward/backward ops (`F64` and `F32`), AdamW/SGD, gradient
clipping, `DeviceMismatch` / `DeviceExecutionFailed` fault paths, and exact
`device_alloc == device_free` byte balance (`tests/tensor_gpu.sh`, Suite 106).
CPU-only hosts and CI runners fail closed at build time for
`--tensor-backend cuda` and honestly report `GPU_HARDWARE_GATE=unrun_missing_gpu`.
Vulkan Compute and Metal backends remain future opt-in targets behind the same
`l001_tensor_device_ops` vtable.

## Context

Milestones M07a (`0067`), M08 (`0068`), M09 (`0070`), and M10 (`0072`) built a
complete CPU `Tensor` and reverse-mode autodiff runtime in
`compiler/tensor_runtime.hpp` behind the `l001_tensor_ops` vtable (`cpu` scalar
oracle, `simd` cache-blocked kernels, and opt-in `blas` CBLAS dispatch),
capable of training and running pure-L001 multi-head causal Transformers
(`examples/tiny_transformer/`) with JSON and binary `L001CKPT` v1 checkpoints.

To scale beyond single-host CPU GEMM without breaking L001's deterministic
ownership, explicit error handling, or single-language authoring model, M07b
requires a strict contract before any GPU runtime code is added.

## Decision

### 1. Stable `Tensor` Handle ABI & Deterministic Device Cleanup

- `l001_tensor` MUST keep its exact private ABI: `sizeof(l001_tensor) == 8` and
  `_Alignof(l001_tensor) == 8` (a single owning pointer to `l001_tensor_node`).
- `l001_tensor_node` extends its internal fields (never visible to L001 source):
  - `uint8_t device_kind` (`L001_TENSOR_DEV_CPU = 0`, `L001_TENSOR_DEV_GPU = 1`)
  - `uint32_t device_index` (default `0`)
  - `void *device_data` and `void *device_grad` (opaque backend buffer handles,
    `NULL` for CPU-resident tensors)
- Iterative `l001_tensor_release` MUST deterministically release `device_data`
  and `device_grad` via the active backend's `free_buffer` hook when
  `node->refs` reaches zero, preserving leak-free scope-exit, early-return, and
  `?` propagation semantics without recursion.

### 2. Explicit Transfers Only (Zero Hidden Host/Device Copies)

- Host-to-device and device-to-host copies MUST NEVER occur implicitly inside
  arithmetic, attention, loss, or optimizer ops.
- Planned L001 surface (deferred until M07b implementation):
  - `std.tensor.gpu_available() -> Bool` (zero-alloc capability probe)
  - `std.tensor.is_gpu(&t) -> Bool` (zero-alloc residency predicate)
  - `std.tensor.to_gpu(&t) -> Result<Tensor, TensorError>` (explicit host ->
    device copy; returns `Err(TensorError.DeviceUnavailable)` if unavailable)
  - `std.tensor.to_cpu(&t) -> Result<Tensor, TensorError>` (explicit device ->
    host copy; returns a CPU-resident `Tensor` usable with `to_f64`/`to_f32`,
    `item_f64`/`item_f32`, and checkpoints)
- Mixing CPU-resident and GPU-resident operands in any tensor op MUST fail
  closed with `TensorError.DeviceMismatch` (never silently migrating data).
- Calling CPU host-memory extractors (`to_f64`, `to_f32`, `grad_f64`,
  `grad_f32`, `item_f64`, `item_f32`, `argmax_row`) on a GPU-resident tensor
  MUST fail closed with `TensorError.DeviceMismatch` (requiring explicit
  `std.tensor.to_cpu(&t)` first).

### 3. Reserved `TensorError` Variants (Deferred Until Implementation)

To preserve source compatibility with existing exhaustive `match` statements on
`TensorError`, these variants are reserved by contract and will only be added
when M07b lands:

- `DeviceUnavailable`: requested GPU backend/driver is absent or initialization
  failed.
- `DeviceMismatch`: operands reside on different devices, or a host-only
  extractor was invoked on a GPU-resident tensor.
- `DeviceExecutionFailed`: GPU kernel launch, command submission, device OOM,
  or synchronization failed.

### 4. Backend Vtable Contract (`l001_tensor_device_ops`)

M07a's `l001_tensor_ops` remains the synchronous CPU GEMM vtable (`cpu`,
`simd`, `blas`). M07b adds an opt-in `l001_tensor_device_ops` table compiled
ONLY when a GPU backend macro (`L001_TENSOR_BACKEND_VULKAN`,
`L001_TENSOR_BACKEND_CUDA`, or `L001_TENSOR_BACKEND_METAL`) is active:

- **Lifecycle & memory**: `name`, `is_available`, `alloc_bytes`, `free_buffer`,
  `copy_h2d`, `copy_d2h`, `zero_buffer`, `sync`.
- **Compute & autodiff kernels** (matching the M02–M10 op set for `F32` and,
  where hardware-supported, `F64`; `F64` on F32-only GPUs MUST fail closed with
  `TensorError.InvalidOperation`, never silently downcast to `F32`):
  - GEMM forward/backward (`matmul`, `matmul_grad_a`, `matmul_grad_b`)
  - Elementwise & activations (`add`, `sub`, `mul`, `add_bias`, `scale`,
    `tanh`, `relu`, `gelu`)
  - Reductions & norms (`sum`, `mean`, `softmax`, `layer_norm`, `mse_loss`,
    `softmax_ce_loss`)
  - Shape & indexing (`transpose`, `embedding`, `reshape`, `slice_cols`,
    `concat_cols`)
  - Gradient & optimizer steps (`grad_norm`, `clip_grad_norm`, `sgd_step`,
    `adamw_step`)

### 5. Backend Priority & Build-Time Fail-Closed CLI

- **Primary cross-vendor target**: **Vulkan Compute** (`<vulkan/vulkan.h>`)
  using precompiled deterministic SPIR-V compute kernels (no user-authored
  shader/kernel DSL inside L001).
- **Opt-in vendor targets**: **CUDA** (`cuBLAS` + C ABI wrapper) and **Metal**
  behind the identical `l001_tensor_device_ops` vtable.
- CLI extension: `--tensor-backend <cpu|simd|blas|vulkan|cuda|metal>` (default
  stays `cpu`). `"tensor_backend"` is already recorded in `*.build.json` and
  incremental cache keys.
- Selecting a GPU backend on a host without its SDK/headers MUST fail closed at
  build time (matching `--tensor-backend=blas`), never silently downgrading to
  `cpu`.

### 6. Mandatory Verification & Honest Evidence Gates

No M07b GPU capability may be marked implemented until all of the following
pass on actual target hardware with pinned receipts:

1. **Differential Forward & Reverse-Mode Autodiff Parity**: Every GPU op matches
   the `--tensor-backend=cpu` oracle and independent Python central
   finite-difference oracles (`tests/tensor_autodiff.py`, `tests/tensor_m08.py`,
   `tests/tensor_m09.py`, `tests/tensor_m10.py`, `tests/model_cpu.py`) within:
   - `F64`: `rtol <= 1e-5`, `atol <= 1e-7`
   - `F32`: `rtol <= 1e-2`, `atol <= 1e-4`
2. **Checkpoint Interoperability**: Training on GPU followed by `to_cpu` and
   saving `L001CKPT` v1 or `examples/tiny_transformer/src/ckpt.l001` JSON MUST
   reload identically on `cpu` and `simd` backends.
3. **Deterministic Resource Hygiene**: Host ASan/UBSan (`-O0`/`-O2`) plus
   device-buffer allocation/free trace balance (`L001_TEST_TENSOR_DEVICE_TRACE`)
   MUST confirm zero leaks across normal exit, `DeviceMismatch`,
   `DeviceUnavailable`, and OOM fault-injection paths.
4. **Honest CPU-Only Host Reporting**: CPU-only hosts MUST report M07b hardware
   gates as `unrun_missing_gpu` and MUST NOT report GPU pass status or make
   speed/throughput claims without pinned comparative receipts.

## Non-Goals

- Adding a GPU kernel/shader syntax or raw device pointers to L001.
- Implicit automatic CPU<->GPU tensor migration or silent `F64 -> F32`
  precision downcasting.
- Distributed multi-GPU / multi-node collective communication (deferred beyond
  M07b).
