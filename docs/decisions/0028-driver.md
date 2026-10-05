# 0028: Manifest CLI and subprocess driver

`l001c init NAME` creates `NAME/l001.toml` and `src/main.l001` without replacing an
existing path. Names follow the manifest's ASCII project-name rule; project
directories and source paths may contain spaces and Unicode. `check`, `build`,
and `run` accept a project directory or `l001.toml`, defaulting to `.`.
Source-file `check`, `build`, and `emit` remain compatible. `run` requires a
manifest. `check` performs semantic checks only. `build` compiles and links but
does not execute the result. `run` explicitly builds, then executes, forwarding
arguments after `--` as distinct argv entries.

The host driver uses `fork`/`execvp`, never a shell. Compiler and program stdout
and stderr are captured separately with a per-stream byte limit and a
truncation diagnostic. `--timeout-ms` bounds each child; SIGINT/SIGTERM cancel
the active process group. Both cases drain or close pipes and reap the child.
Native source, include, and library paths from the manifest are validated by
the resolver and passed as argv data. `doctor` probes the selected C compiler
and its C17 compile/link SDK with a temporary trivial C file; the default
Clang probe requests LLD. Linux x86-64 is the development target. GCC remains
a local fallback, not Clang/LLD or Windows parity evidence.

The native compiler writes to `<output>.partial-<pid>`. Failure, timeout, and
cancellation remove that partial executable but retain generated C units for
inspection. Successful builds publish `<output>`, `<output>.build.json`, and a
profile-local `l001.lock`. Metadata records compiler/backend versions, target,
profile, exact compiler argv/flags, source/native/dependency hashes, and
artifact paths. The lock records local content hashes and selected toolchain.
`doctor [PROJECT]` also validates a manifest when given a path or when run
inside a project, and reports the selected host target and profile. `run`
writes `<output>.run.json` with the forwarded exit status, timeout,
cancellation, and stream truncation flags. This metadata is separate from
program streams.

Command exits are 0 success, 1 source/check failure, 2 invocation or manifest
configuration failure, 3 native toolchain/SDK failure, and 4 internal compiler
failure. Cancellation returns 130. Toolchain timeout returns 3 with an explicit
diagnostic. `run` forwards its program's exit status, uses 124 for program
timeout and 130 for cancellation, and records the cause in `.run.json` because
a program can itself choose those numeric exits. Signals map to 128 plus the
signal number. Child output is bounded; it is not suitable as an unbounded
log sink. Versioned JSON diagnostics are described in decision 0036; Windows
support and SDK parity remain separate work.
