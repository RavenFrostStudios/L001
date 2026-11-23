# L001 CPU 2-Layer MLP Demonstration (`examples/mlp_xor`)

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

Bounded CPU demonstration application implementing owner-approved decisions
`C01`–`C04` ([decision 0061](../../docs/decisions/0061-native-resources-and-cpu-model-decisions.md))
for milestones `M04`–`M06`:

- **Model & training loop authored in L001** (`src/main.l001`): 2-layer MLP
  (`4 -> 8 -> 2`, `Tanh` hidden activation, `Softmax` cross-entropy loss, `SGD`
  optimizer) trained on a deterministic 4-feature non-linear XOR cluster dataset
  (16 training samples, 8 unseen held-out evaluation samples) in both `F64` and
  `F32`.
- **Versioned binary checkpoint with SHA-256 integrity** (`src/checkpoint.l001`,
  `native/ckpt_codec.c`): writes and validates `L001CKPT` v1 files using
  owned streaming `File` handles (`std.fs.open_write/open_read/read_chunk/write_chunk/flush/close`)
  and scoped C-FFI scalar array views (`l001_slice_const_*` / `l001_slice_mut_*`).
- **Zero Python in the deployed execution path**: once compiled via
  `l001c build examples/mlp_xor`, the standalone native executable performs
  training, checkpoint save/reload, and inference with no Python runtime.
- **Verification**: verified locally on Linux x86-64 GCC (debug, release, and
  ASan/UBSan) by `tests/model_cpu.sh` and independent Python verifier
  `tests/model_cpu.py`. GPU/distributed execution (`M07`) and cross-platform
  CI/Clang/Windows gates remain separate.
