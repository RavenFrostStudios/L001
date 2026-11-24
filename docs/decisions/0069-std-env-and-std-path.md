# Decision 0069: `std.env` and Pure Lexical `std.path`

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Status

Implemented and verified locally on Linux x86-64 GCC 13 (`tests/std_env_path.sh`, suite 97).

## Context

Real-world Track A CLI tools in L001 already have `std.process` (argv),
`std.console`, `std.fs` (whole-file and streaming `File`), `std.text` (UTF-8
slicing), `std.json`, and `Map<K, V>`, but still lacked standard host
environment lookup (`std.env`) and deterministic lexical path helpers
(`std.path`).

## Decision

1. **`std.env` (Requires `!{io}` effect)**:
   - `std.env.get(name: &Text) -> Option<Text>`:
     - Returns `None` for empty names, names containing NUL (`\0`) or `'='`, or unset variables.
     - Returns `Some(Text)` when set (including `Some("")` for variables set to an empty string), validating UTF-8 identically to `std.process.arg` (trapping with exit 101 on malformed UTF-8).
   - `std.env.current_dir() -> Result<Text, IoError>`:
     - Queries the host current working directory using a dynamically grown buffer (`getcwd` on POSIX, `_getcwd` on `_WIN32`), validating UTF-8 (`EILSEQ` on malformed UTF-8) and returning `Err(IoError { code })` on OS or allocation failure.
2. **`std.path` (Pure — Zero `!{io}` effect, Zero Filesystem Syscalls)**:
   - `std.path.join(base: &Text, child: &Text) -> Text`:
     - Pure POSIX-style lexical join: empty `child` returns clone of `base`; absolute `child` (leading `'/'`) or empty `base` returns clone of `child`; otherwise joins with a single `'/'` without duplicating a trailing `'/'` on `base`.
   - `std.path.is_absolute(path: &Text) -> Bool`:
     - Zero-allocation check returning `true` iff `path` begins with `'/'`.
   - `std.path.file_name(path: &Text) -> Option<Text>`:
     - Strips trailing `'/'`, returns the final component as `Some(Text)`, or `None` for empty paths, root-only paths (`"/"`, `"///"`), `"."`, or `".."`.
   - `std.path.parent(path: &Text) -> Option<Text>`:
     - Strips trailing `'/'`, returns `None` if no `'/'` precedes the final component or the path is root/empty; returns `Some("/")` when the parent is root, or `Some(prefix)` with trailing slashes stripped.
   - `std.path.extension(path: &Text) -> Option<Text>`:
     - Extracts the substring after the last `'.'` in `file_name(path)`, returning `None` if `file_name` is `None`, no `'.'` exists, the only `'.'` is at byte 0 (dotfiles such as `".bashrc"`), or `'.'` is the final byte (such as `"foo."`).
3. **UTF-8 Preservation & Cost Transparency**:
   - Because `'/'` (`0x2F`) and `'.'` (`0x2E`) are 7-bit ASCII bytes, slicing valid UTF-8 `Text` at those boundaries always yields valid UTF-8 without re-decoding.
   - `inspect cost` records `std.env.*` and allocating `std.path.*` calls as `allocation`, and `std.path.is_absolute` as zero-allocation.
   - Conditional C17 emission keeps generated C free of `std.env` / `std.path` helpers when unused.

## Consequences

- Pure functions can manipulate paths via `std.path.*` without declaring `!{io}`, while environment access via `std.env.*` remains explicitly effect-checked under `!{io}`.
- Capability `std_env_and_path` is published in lockstep across `compiler/capabilities.hpp`, `schemas/capabilities-v1.json`, and `docs/feature-map.json`.
