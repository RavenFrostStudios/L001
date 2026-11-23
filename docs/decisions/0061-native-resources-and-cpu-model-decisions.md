# 0061: Owner Decisions C01–C04 — Native Resources, Scoped FFI Views, and CPU Model Runtime

Records the owner-approved selections for `C01`–`C04` from
[python-model-next-phases-2026-10-17.md](../planning/python-model-next-phases-2026-10-17.md)
and [preparation-status-v1.json](../../benchmarks/model_prep/preparation-status-v1.json),
unblocking the bounded CPU milestone sequence `M01`–`M06` and unifying owned
native handles across streaming `std.fs` and tensor/autodiff execution.

## Approved Decisions

### C01: Native CPU Tensor and Autodiff Backend
- **Selection:** Minimal in-repo C17 CPU tensor and reverse-mode autodiff runtime
  (RavenFrostStudios / MIT-compatible in-repo C17 source, zero external downloads
  or third-party binary blobs).
- **Rationale:** Guarantees deterministic offline builds, full ASan/UBSan
  visibility across both L001-generated code and the tensor runtime, trivial
  Linux GCC/Clang and Windows MSVC C17 portability, and zero Python requirement
  in deployed binaries.
- **Boundary:** CPU-only scope for `M01`–`M06`; GPU/device/distributed execution
  (`M07`) remains unapproved and unrun.

### C02: Unified Owned Opaque Native Resource and Scoped Buffer ABI
- **Selection:** Compiler-managed owned opaque handle types (`File` for bounded
  streaming `std.fs`, and `Tensor` in `M02+`) paired with scoped C-FFI scalar
  array buffer views (`&Array<S>` / `&mut Array<S>` for non-Unit scalar `S`).
- **Ownership & Safety Rules:**
  - Native handles are non-Copy, non-Clone, move-only owned types tracked by
    L001's move checker and MIR drop-flag machinery. No pointers disguised as
    Copy integers and no stored borrows are introduced.
  - Handles release deterministically in reverse lexical order on scope exit,
    `return`, `?` propagation, `break`/`continue`, or overwrite; explicit
    consuming close (`std.fs.close(move f) -> Result<Unit, IoError>`) surfaces
    flush/close errors while statically preventing use-after-close and
    double-close.
  - Scoped C-FFI scalar array views cross `extern "C"` as value structs
    `l001_slice_const_<scalar>` (`{ const T *data; size_t length; }`) and
    `l001_slice_mut_<scalar>` (`{ T *data; size_t length; }`). Capacity is not
    exposed, so native C code cannot reallocate or resize L001 arrays.
  - Conservative root-overlap checks prevent aliasing `&mut Array<S>` with
    another borrow of the same root in a single call. Owned values, general
    non-array borrows (`&I64`, `&mut I64`, `&Text`, `&Record`), array-of-owned
    views (`&Array<Text>`), variadics, and callbacks remain rejected with
    `L001-FFI-001`.

### C03: Bounded CPU Demonstration Model (M04–M06)
- **Selection:** 2-layer MLP (`4 -> 8 -> 2`) with `Tanh`/`ReLU` activations,
  `MSE` / cross-entropy loss, and `SGD` optimizer on deterministic synthetic
  non-linearly-separable data (e.g., 2D XOR lifted to 4 features / synthetic
  clusters).
- **Requirement:** Model architecture, parameter initialization, forward pass,
  backward pass, SGD update loop, held-out evaluation, checkpoint save/reload,
  and native inference are authored in L001 source (not a single native
  "train_everything" call).

### C04: Predeclared Numerical Tolerance, Checkpoint Format, and Verifier Policy
- **Dual-precision policy (declared before candidate execution):**
  - **`F64` gradient verification gate:** central finite-difference step
    `eps = 1e-6`, tolerances `rtol = 1e-5`, `atol = 1e-7` on smooth
    differentiable test points; wrong-sign, transpose, and scaling negatives
    must fail closed.
  - **`F32` runtime & checkpoint smoke:** `rtol = 1e-2`, `atol = 1e-4` for
    finite-difference smoke and bit-exact round-trip agreement across save/reload.
- **Checkpoint format:** Versioned binary format (`L001CKPT` magic header,
  format version `1`, parameter count, named tensor metadata with dtype/shape,
  little-endian raw payload, and trailing SHA-256 digest over header + payload).
  Reload rejects bad magic, unsupported versions, truncated files, digest
  mismatches, and shape/dtype/name mismatches.
- **External verifier (`B-MODEL-CPU`):** Independent Python verifier using
  exact/high-precision reference math and central finite differences against the
  compiled native L001 binary, emitting evidence validated against
  [model-evidence-v1.json](../../benchmarks/model_prep/schemas/model-evidence-v1.json)
  and [checkpoint-receipt-v1.json](../../benchmarks/model_prep/schemas/checkpoint-receipt-v1.json).

## Milestone Execution Order
1. **M01:** Built-in owned `File` handle + bounded streaming `std.fs` (`open_read`,
   `open_write`, `read_chunk`, `write_chunk`, `flush`, `close`) + scoped
   `&Array<S>` / `&mut Array<S>` C-FFI buffer views + ASan/UBSan safety tests.
2. **M02–M03:** In-repo C17 CPU `Tensor` handle, forward ops, and reverse-mode
   autodiff tape + independent gradient/negative tests.
3. **M04–M06:** L001 2-layer MLP training/eval, versioned SHA-256 checkpoint
   save/reload, native zero-Python deployment, and independent `B-MODEL-CPU`
   verification.

## Evidence Scope
Local Linux x86-64 GCC and ASan/UBSan checks establish local development
verification only; cross-target Clang/LLD, Windows MSVC, and clean-checkout CI
claims require separate refreshed external gate runs.
