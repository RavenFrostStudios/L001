# Decision 0074: `std.fs` Directory & Metadata Helpers

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Status

Implemented and verified locally on Linux x86-64 GCC (`tests/std_fs_dir.sh`, suite 102).

## Context

L001 already provides byte/text whole-file I/O (`read_bytes`, `read_text`,
`write_bytes`, `write_text`), bounded streaming `File` handles (`open_read`,
`open_write`, `read_chunk`, `write_chunk`, `flush`, `close`), environment
inspection (`std.env`), and pure lexical paths (`std.path`). Real-world CLI
and model-artifact workflows also need effect-checked existence/kind probes,
idempotent recursive directory creation, and deterministic directory listing
without dropping to C-FFI.

## Decision

Add five effect-checked (`!{io}`) primitives to `std.fs` lowered through
`MirOpKind::Fs` with conditionally emitted C17 helpers (zero overhead in
programs that do not call them):

1. `std.fs.exists(&path) -> Bool !{io}` — returns `true` iff `stat` succeeds;
   returns `false` for missing, empty, or embedded-NUL paths.
2. `std.fs.is_file(&path) -> Bool !{io}` — returns `true` iff `stat` succeeds
   and the path refers to a regular file.
3. `std.fs.is_dir(&path) -> Bool !{io}` — returns `true` iff `stat` succeeds
   and the path refers to a directory.
4. `std.fs.mkdir_all(&path) -> Result<Unit, IoError> !{io}` — creates missing
   parent directories and the target directory; idempotent when the target
   already exists as a directory; returns typed `IoError` (`EINVAL` on embedded
   NUL, `ENOENT` on empty path, `EEXIST`/`ENOTDIR` on collision with a regular
   file).
5. `std.fs.list_dir(&path) -> Result<Array<Text>, IoError> !{io}` — returns all
   entry names in `path` excluding `.` and `..`, validated as UTF-8 (`EILSEQ`
   on malformed entry bytes with leak-free cleanup of prior entries), and
   sorted deterministically in unsigned-byte lexicographical order.

## Inspect & Verification Contract

- All five operations require `!{io}` (`L001-EFFECT-002` when missing).
- `inspect cost` classifies `std.fs.list_dir` as an allocation site and treats
  `exists`, `is_file`, and `is_dir` as zero-allocation/zero-mutation predicates.
- Capability `std_fs_dir_and_metadata` is registered in lockstep across
  `compiler/capabilities.hpp`, `schemas/capabilities-v1.json`, and
  `docs/feature-map.json`.
- Local Linux GCC verification covers debug/release behavior, non-UTF-8 entry
  `EILSEQ` cleanup, `!{io}` effect negatives, `inspect cost`, ASan/UBSan
  (`-O0`/`-O2`), and formatter checks. Windows/Clang/CI gates remain external.
