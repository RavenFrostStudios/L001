# Decision 0076: `export "C" fn` and Reentrant C17 Library Emission

Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.

## Context

L001 programs previously compiled only into standalone executables with a
generated `int main(int argc, char **argv)` entry adapter storing process
arguments in global `l001_process_argc`/`l001_process_argv`. Native hosts
(such as Android JNI in `examples/android_token_demo/native/bridge.c`) had to
rename `main` via preprocessor macro, serialize calls with a mutex around the
process-argument globals, and shuttle outputs through a custom callback.

## Decision

Add first-class public C ABI exports and C17 library emission:

1. **Syntax:** `export "C" fn name(params...) -> Ret [!{ effects }] { body }`.
   - `export` is parsed as a contextual top-level declaration starter; combining
     `pub export "C"` is rejected (`L001-SYN-005`).
   - Exported C symbol names are unmangled across single-file and multi-module
     builds, validated against C keywords and reserved compiler prefixes
     (`L001-FFI-001`), and collide if duplicated across modules.
   - Other L001 modules may also call an `export "C" fn` via qualified module
     access.
2. **Safe C ABI boundary:**
   - Supported types: non-Unit scalars (`Bool`, `I8..I64`, `U8..U64`, `USize`,
     `F32`, `F64`), `Unit` as return type (emitted as C `void`), nonempty plain
     Copy records with non-Unit scalar fields (passed/returned by value with
     public C `struct` typedefs), and read-only scoped scalar array views
     (`&Array<S>` mapped to `l001_slice_const_<s>` `{ const T *data; size_t length; }`).
   - Mutable borrowed arrays (`&mut Array<S>`) are rejected on `export "C" fn`
     (`L001-FFI-001`) because L001 resizing operations (`push`/`reserve`/`extend`)
     would call `realloc` on caller-owned memory.
   - Owned values (`Text`, `Array<T>`, `Map<K, V>`, `Json`, `File`, `Tensor`),
     enums, and non-array borrows remain rejected (`L001-FFI-001`).
   - Generated C wrappers trap on `data == NULL && length > 0` for slice
     arguments and copy plain record fields explicitly without struct aliasing.
3. **CLI and artifacts:**
   - `l001c build PATH --c-lib shared -o LIB` compiles a position-independent
     shared library (`-shared -fPIC -fvisibility=hidden -DL001_BUILDING_SHARED`
     on GCC/Clang; `/LD /DL001_BUILDING_SHARED` on MSVC) and emits `<LIB>.h`.
   - `l001c build PATH --c-lib static -o LIB` compiles object units (`-c -fPIC`
     / `/c`) and archives them (`ar rcs` / `lib /OUT:`), emitting `<LIB>.h`.
   - `l001c emit PATH --kind c-lib` emits reentrant single-TU C17 library source
     without `int main(...)`.
   - `l001c emit PATH --kind c-header` emits the standalone C17/C++ public
     header.
   - `--c-lib` requires at least one `export "C" fn` (`L001-CHECK-001`), does
     not require `main()`, and stays separate from the existing analysis-only
     `--library` mode.
   - Exported functions are marked `L001_API` (`__attribute__((visibility("default")))`
     on ELF / `__declspec(dllexport)` on Windows) so shared libraries hide
     internal `l001_*` runtime symbols.

## Verification

Verified by registered suite `tests/c_lib_export.sh` (debug/release shared and
static libraries, single-file and multi-module projects, `Tensor` inference
exported to C, concurrent `pthread` reentrancy, ELF dynamic symbol visibility,
standalone C17 `-Wall -Wextra -Wpedantic -Werror` header check, ASan/UBSan
`-O0`/`-O2`, negative rejections, and `fmt --check`).
