# Decision 0067: M07 Opt-In Accelerator Backend Scope Behind `Tensor`

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Status

- **M07a (`l001_tensor_ops` vtable + `--tensor-backend=cpu|simd|blas`)**: Implemented and verified locally on Linux x86-64 GCC for `cpu` (default oracle) and `simd` (in-repo cache-blocked `32x32x64` microkernels with portable `restrict` auto-vectorization and optional AVX2/FMA fast path). `blas` CBLAS dispatch (`cblas_dgemm`/`cblas_sgemm` via `-DL001_TENSOR_BACKEND_BLAS -lopenblas`) is wired and fails closed when `<cblas.h>`/`libopenblas` is absent on host (unrun on hosts without OpenBLAS dev headers). Verified by `tests/tensor_m07a.sh` (suite 95).
- **M07b (Opt-in GPU device handle & explicit transfer)**: Detailed ABI, vtable, explicit-transfer, and verification contract recorded in [decision 0075](0075-m07b-gpu-tensor-backend-contract.md) (design contract only; not yet implemented and unverified on CPU-only hosts).

## Context

Milestones M02–M06 delivered an in-repo C17 CPU `Tensor` handle with
reverse-mode automatic differentiation (`compiler/tensor_runtime.hpp`) and a
verified 2-layer MLP (`examples/mlp_xor`) with SHA-256 checkpoints and an
independent Python oracle (`tests/model_cpu.sh`). As recorded in
[language-assessment-and-roadmap-notes-2026-11-21.md](../planning/language-assessment-and-roadmap-notes-2026-11-21.md),
hardware acceleration (SIMD, BLAS, and GPU) was moved into the "Planned / Not
Yet" track behind the single unified `Tensor` abstraction rather than splitting
the language.

## Decision: Architectural Boundaries for M07

1. **Single Language Surface (Zero Source Split)**:
   - User L001 programs continue to program against the existing `Tensor` handle
     and `std.tensor.*` API with explicit `Result<..., TensorError>` error
     handling and deterministic move-only ownership.
   - No CUDA/HIP/WGSL kernel DSL, raw device pointers, or implicit host/device
     transfers enter the L001 core language.
2. **CPU Runtime Remains the Golden Reference Oracle**:
   - The in-repo scalar C17 CPU runtime (`compiler/tensor_runtime.hpp`) stays
     the default, zero-external-dependency backend (`--tensor-backend=cpu`).
   - Every accelerated backend MUST pass differential forward and reverse-mode
     gradient verification against the CPU runtime and the independent central
     finite-difference Python oracle (`tests/tensor_autodiff.py` and
     `tests/model_cpu.py`) within explicit, documented dtype tolerances:
     - `F64`: `rtol <= 1e-5`, `atol <= 1e-7` (matching C04 finite-difference gate)
     - `F32`: `rtol <= 1e-2`, `atol <= 1e-4`
3. **Phased Delivery Order**:
   - **M07a — CPU SIMD / BLAS (`--tensor-backend=blas` or opt-in OpenBLAS/Accelerate)**:
     - Accelerate `matmul` (`dgemm`/`sgemm`) and elementwise loops behind an
       internal C17 backend vtable (`l001_tensor_ops`) while keeping the autograd
       tape and memory lifecycle identical to M02–M03.
     - Zero change to `Tensor` ABI (`8` bytes, align `8`) or `L001CKPT` v1
       checkpoint format.
   - **M07b — Opt-In GPU Device Handle & Explicit Transfer (`Vulkan Compute` / `CUDA` / `Metal`)**:
     - Introduce explicit device selection (`std.tensor.device_available(...)`,
       `std.tensor.to_device(...)`, `std.tensor.to_cpu(...)`) so host/device
       copies are NEVER hidden and always surface `Result<Tensor, TensorError>`
       (adding `TensorError.DeviceUnavailable` only when M07b lands).
     - Keep CPU fallback mandatory when no GPU driver/SDK is present on host.
4. **Honest Evidence & Governance**:
   - CPU-only hosts MUST mark M07b GPU gates as `unrun_missing_gpu` (never
     passing by skipping).
   - No speed or throughput claims may be made without pinned, reproducible
     measurement receipts comparing identical model workloads and checkpoints.

## Non-Goals

- Custom user-authored GPU shader/kernel syntax inside L001.
- Distributed multi-node training or implicit automatic host-device migration.
- Breaking changes to `L001CKPT` v1 checkpoint interoperability between CPU and
  accelerated backends.
