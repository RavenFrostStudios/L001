# Decision 0077: Native `test` Blocks and Selective Incremental Test Runner

Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.

## Context

`test` was previously reserved as a future keyword and `l001c test` returned
`L001-UNSUPPORTED-001`. Verifying L001 programs required external Bash or
Python harnesses, and re-running full suites after small single-module edits
created avoidable wait time in tight human and AI-agent edit-check loops.

## Decision

Promote `test` to a first-class declaration keyword and implement `l001c test`:

1. **Syntax and semantics:**
   - Top-level declaration: `test "name" [!{ effects }] { statements... }`.
   - Implicit `Unit` return (falling off the end drops owned locals and returns
     `()` cleanly); explicit `pub test` and empty names are rejected
     (`L001-SYN-005`), and duplicate test names within one module are rejected
     (`L001-CHECK-001`).
   - Built-in assertion intrinsic: `std.assert(cond: Bool, msg: &Text) -> Unit`
     (pure, zero effects, traps with exit 101 and source line via `l001_panic`
     when `cond` is `false`; classified as a trap site by `inspect cost`).
   - Effects are checked identically to regular functions: pure tests cannot
     call `!{ io }` or `!{ ffi }` functions unless declared.
   - Test blocks are excluded from `unit.interface_hash` (so editing tests does
     not invalidate importers) and omitted from normal executable / `--c-lib`
     C emission (zero production binary overhead).
2. **Isolated test runner (`l001c test`):**
   - Works on both single `.l001` files and `l001.toml` manifest projects
     without requiring `main()`.
   - Supports `--cc`, `--release`, `--tensor-backend`, `--filter <substr>`,
     `--incremental`, `--json`, and `--timeout-ms`.
   - Emits a C17 `TestRunner` entry adapter dispatching each test by 0-based
     index; `l001c test` runs each uncached test in its own isolated child
     process so a trap or assertion failure never aborts remaining tests.
3. **Sound selective incremental caching (`--incremental`):**
   - Each test's cache stamp hashes compiler binary hash, runtime cache epoch,
     backend toolchain/flags/profile/tensor-backend, native inputs, the test's
     qualified name, and the full source hashes of every module in its owning
     module's transitive import closure.
   - Passing tests are recorded in `.l001-cache/test-state-v1.txt`; failing
     tests are never cached and erase any stale pass entry.
   - Editing an unrelated sibling module leaves unaffected modules' transitive
     stamps unchanged, so their tests report `CACHED` and are skipped. When all
     selected tests hit cache, C emission and native compilation are skipped
     entirely.

## Verification

Verified by registered suite `tests/native_test_runner.sh` (Suite 104) along
with updated `tests/source_lexer.sh` and `tests/m4_gate.sh`.
