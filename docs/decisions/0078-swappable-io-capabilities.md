# Decision 0078: Swappable `!{ io }` Capabilities via Scoped `IoMock`

Status: Implemented and verified locally on Linux x86-64 (Suite 105 `tests/io_capabilities.sh`).

## Context

L001 explicitly tracks external I/O effects via `!{ io }` and ships native unit tests (`test "name" !{ io } { ... }`, ADR 0077), but testing I/O-performing functions previously required mutating host directories, process environment variables, or subprocess stdout/stderr pipes.

Full algebraic effect handlers or polymorphic capability traits would introduce implicit dynamic dispatch, higher-order closures, or hidden runtime overhead for ordinary code.

## Decision

Introduce a built-in, move-only, non-cloneable RAII handle `IoMock` (`l001_io_mock`, 8-byte layout, `cloneable = false`) and scoped `std.io.*` intrinsics that temporarily swap the active `!{ io }` backend for an isolated in-memory virtual environment:

1. **Public `std.io.*` surface (all require `!{ io }`):**
   - `std.io.mock_begin() -> IoMock` — allocates a fresh hermetic mock environment (default `cwd = "/mock"`, empty virtual filesystem, empty virtual env, empty virtual argv, empty captured stdout/stderr) and pushes it onto the active capability stack.
   - `std.io.mock_set_file(&mut IoMock, &Text, &Text) -> Unit` — seeds or overwrites a virtual file and automatically creates missing parent virtual directories.
   - `std.io.mock_set_env(&mut IoMock, &Text, &Text) -> Unit` — seeds or overwrites a virtual environment variable.
   - `std.io.mock_set_cwd(&mut IoMock, &Text) -> Unit` — updates the virtual working directory and registers it as a virtual directory.
   - `std.io.mock_set_args(&mut IoMock, &Array<Text>) -> Unit` — sets the virtual process argv list.
   - `std.io.mock_stdout(&IoMock) -> Text` — returns captured `std.console.print_*` output.
   - `std.io.mock_stderr(&IoMock) -> Text` — returns captured `std.console.eprint_*` output.
   - `std.io.mock_get_file(&IoMock, &Text) -> Option<Text>` — inspects a virtual file (returns `None` if absent or non-UTF-8).

2. **Intercepted operations while an `IoMock` is active:**
   - `std.console.{print,eprint}_{i64,usize,text}` capture into `stdout_buf` / `stderr_buf`.
   - `std.fs.{read_bytes,read_text,write_bytes,write_text,exists,is_file,is_dir,mkdir_all,list_dir}` operate hermetically on the in-memory virtual filesystem (preserving POSIX-style error codes: `ENOENT`, `EISDIR`, `ENOTDIR`, `EEXIST`, `EINVAL`, `EILSEQ`).
   - `std.fs.{open_read,open_write}` fail closed with `ENOSYS` while mocked so streaming `File` handles cannot escape to host disk.
   - `std.env.{get,current_dir}` read exclusively from virtual env and virtual cwd (host env is hidden).
   - `std.process.{arg_count,arg}` read exclusively from virtual argv (host argv is hidden).

3. **RAII nested scopes & zero-overhead default emission:**
   - Dropping an `IoMock` (deterministically on scope exit, early `return`, `break`, `continue`, or `?` propagation) unlinks its state from `l001_active_io_mock`, restoring the previous `IoMock` (if nested) or real host OS I/O, and frees all virtual buffers.
   - Programs that do not reference `IoMock` or `std.io.*` emit zero mock runtime code (`L001_HAS_IO_MOCK` is omitted) and pay zero runtime branches.
   - `IoMock` is rejected across `extern "C"` / `export "C"` (`L001-FFI-001`), cannot be cloned in `Array`/`Map`, and is reserved against user `record`/`enum` shadowing.

## Verification

Verified by registered suite `tests/io_capabilities.sh` (Suite 105) covering standalone builds (debug/release), native `l001c test` integration, nested scopes, early-return/`?` cleanup, host IO restoration after drop, ASan/UBSan leak checks (`-O0` and `-O2`), `inspect cost`, `fmt --check`, and negative diagnostics.
