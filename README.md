# L001

Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.  
Dual-licensed under [Apache-2.0](LICENSE-APACHE) or [MIT](LICENSE-MIT), at your option.

**L001** is a statically typed, memory-safe systems and machine-learning language implemented in C++20 that compiles to inspectable, portable **C17** via an external C compiler and linker (`gcc`, `clang` + `lld`, Windows MSVC, or Android NDK).

L001 is designed for explicit, deterministic code that both humans and AI coding agents can write, audit, and verify cleanly:

- **Explicit ownership without lifetimes:** Move-only owned resources (`Text`, `Array<T>`, `Map<K, V>`, `Json`, `File`, `IoMock`, `Tensor`) with `&T` / `&mut T` scoped borrows, explicit `move`, no garbage collector, no hidden copies, and no lifetime annotations.
- **Explicit effects, testing & swappable I/O:** Side effects are declared in function signatures (`!{ io, ffi }`), arithmetic traps on overflow, fallible operations return explicit `Result<T, E>` / `Option<T>` with `?` propagation, native `test "name" { ... }` blocks run incrementally via `l001c test`, and `IoMock` (`std.io.*`) swaps `!{ io }` to a scoped hermetic sandbox with zero overhead when unused.
- **C17 interoperability & library emission:** Call C via `extern "C"` (`!{ ffi }`) or export reentrant C ABI shared/static libraries with generated C17/C++ headers via `export "C" fn` and `l001c build --c-lib shared|static`.
- **Built-in differentiable `Tensor` & autodiff (CPU + opt-in CUDA GPU):** In-repo C17 `Tensor` handle (`F64`/`F32`) with reverse-mode automatic differentiation, AdamW/SGD optimizers, gradient norm/clipping, selectable `--tensor-backend <cpu|simd|blas|cuda>` (zero-`nvcc` CUDA Driver API + embedded PTX backend with explicit `to_gpu`/`to_cpu` transfers), and standalone zero-Python inference binaries.
- **Agent- & tool-friendly compiler:** Canonical formatter (`fmt`), structured JSON diagnostics (`--diagnostics json`), machine-readable capability snapshot (`capabilities --json`), static allocation/mutation inspection (`inspect cost`), checked edits (`edit`), and incremental per-module interface caching.

## Quick Taste

```l001
module main;

fn forward(xs: &Tensor, w: &Tensor, b: &Tensor) -> Result<Tensor, TensorError> {
    let prod: Tensor = std.tensor.matmul(xs, w)?;
    return std.tensor.add_bias(&prod, b);
}

fn main() -> I32 !{ io } {
    std.console.print_text(&"Hello from L001");
    return 0;
}
```

For full syntax and rules, see the [language reference](docs/reference.md), [LLM quick reference](docs/llm-quick-reference.md), [grammar](docs/grammar.ebnf), [feature map](docs/feature-map.json), and [capability snapshot](schemas/capabilities-v1.json).

## Build and Test

Linux x86-64 prerequisites: a C++20 compiler, GCC (or Clang + LLD) with C17 support, Bash, Python 3, PyYAML, `ripgrep`, and `bubblewrap` with working unprivileged namespaces. CMake 3.20+ and Ninja support preset builds.

```sh
cmake --preset debug
cmake --build --preset debug
bash tests/all.sh
```

Without CMake:

```sh
mkdir -p build
bash tests/build_compiler.sh build/l001c
```

The full aggregate runs 106 registered test suites (defaulting to GCC; `L001_TEST_CC=clang bash tests/all.sh` selects Clang/LLD). Isolated benchmark tests fail closed when their sandbox is unavailable and never fall back to host execution. See [setup and reproduction](docs/local-handoff.md).

## Run a Program

```sh
build/l001c check examples/m0_exit.l001
build/l001c build examples/m0_exit.l001 --cc gcc -o build/m0_exit
build/m0_exit
```

`examples/m0_exit.l001` exits with status `43`. `check` and `build` never execute source programs; `run` does. Generated C remains inspectable beside build artifacts.

## Examples

- [Iris Softmax Classifier](examples/iris_classifier/README.md) — Pure-L001 classifier on UCI `bezdekIris.data`: validates rows, trains 400 F64 SGD steps, saves/reloads JSON checkpoints, predicts without Python, and cross-checks against CPython and central finite differences.
- [Tiny Transformer](examples/tiny_transformer/src/main.l001) — Pure-L001 2-head causal self-attention model with AdamW, gradient clipping, JSON checkpointing, and next-token prompt generation across `cpu`, `simd`, and `blas` backends.
- [Android Token Lab](examples/android_token_demo/README.md) — Offline Android demo compiling the Tiny Transformer's generated C17 into a JNI native library (`arm64-v8a` / `x86_64`) via Android NDK.
- [MLP XOR](examples/mlp_xor/README.md) — 2-layer MLP with SHA-256 binary checkpoints (`L001CKPT`) and zero-Python deployment verification.
- [JSONL Metrics CLI](examples/jsonl_metrics/src/main.l001) — Standalone JSONL log metrics analyzer built with `std.fs`, `std.json`, and `Map<K, V>`.
- [Minimal Exit Example](examples/m0_exit.l001) — Smallest build/run smoke program.

## Scope, Evidence, and Limits

L001 is an active, intentionally scoped experimental compiler — not a drop-in C++/Rust replacement or formal verifier (`verify`, `eval`, contracts, general compile-time evaluation, and Vulkan/Metal/distributed GPU backends — see [ADR 0075](docs/decisions/0075-m07b-gpu-tensor-backend-contract.md) — remain unimplemented).

Verification claims are always bound to their recorded revision, target, tools, and flags:

- Manual GitHub Actions workflows (`.github/workflows/external-gates.yml`) exercise clean-checkout Linux GCC, Clang/LLD compiler & full 106-suite parity, ASan/UBSan compiler instrumentation, live OpenBLAS (`--tensor-backend blas`), and Windows Server 2022 MSVC compilation probes (CPU-only CI runners honestly report `GPU_HARDWARE_GATE=unrun_missing_gpu`).
- The portable [evidence index](docs/evidence/gates-v1.json) starts unrun on a fresh checkout; historical snapshots do not automatically verify modified revisions.
- See [limitations](docs/limitations.md), [evidence scope](docs/evidence/README.md), [conformance](docs/conformance.md), [differential fuzzing](docs/differential-fuzz.md), and the [technical decision log](docs/decisions/0001-m0.md).
- [Agent](benchmarks/agent/README.md) and [runtime](benchmarks/runtime/README.md) benchmark harnesses run local mock/isolation checks in CI and never invoke paid providers.

## License and Attribution

Original L001 code, runtime support, examples, and tests are dual-licensed under either:

- [Apache License, Version 2.0](LICENSE-APACHE)
- [MIT License](LICENSE-MIT)

at your option. L001 makes no ownership or license claims over user programs or binaries compiled with `l001c`. See [NOTICE](NOTICE) for project attribution and [dependency notices](docs/DEPENDENCIES.md) for third-party data/tool attributions.
