#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cc="${L001_TEST_CC:-gcc}"
count=0

bash "$root/tests/build_compiler.sh" "$tmp/l001c"

# 1. Bounded streaming File I/O (debug + release + ASan/UBSan).
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$root/tests/fixtures/native_resources/stream_fs.l001" \
        -o "$tmp/stream-$profile" --cc "$cc" "${flags[@]}"
    "$tmp/stream-$profile" "$tmp/stream-$profile.bin"
    count=$((count + 1))
done

# 2. Deterministic File resource close vs automatic drop trace.
"$tmp/l001c" emit "$root/tests/fixtures/native_resources/drop_trace.l001" --kind c >"$tmp/drop_trace.c"
l001_native_cc -std=c17 -O0 -DL001_TEST_RESOURCE_TRACE "$tmp/drop_trace.c" -o "$tmp/drop_trace"
"$tmp/drop_trace" "$tmp/trace.bin" >"$tmp/trace_out" 2>"$tmp/trace_err"
expected_trace=$'resource_close:file\nresource_drop:file\nresource_drop:file'
actual_trace="$(cat "$tmp/trace_err")"
[[ "$actual_trace" == "$expected_trace" ]] || {
    echo "unexpected File resource trace:" >&2
    printf 'expected:\n%s\nactual:\n%s\n' "$expected_trace" "$actual_trace" >&2
    exit 1
}
count=$((count + 1))

# 3. Allocation failure during read_chunk returns Err(IoError) cleanly without trapping or leaking.
cat >"$tmp/alloc_fail.l001" <<'L001'
module alloc_fail;
fn run(path: &Text) -> Result<I32, IoError> !{io} {
    var f: File = std.fs.open_read(path)?;
    let r: Result<Array<U8>, IoError> = std.fs.read_chunk(&mut f, 64);
    match move r {
        Ok(_b) => { return Ok(1); },
        Err(e) => {
            if e.code == 0 { return Ok(2); }
            return Ok(0);
        },
    }
}
fn main() -> I32 !{io} {
    let arg: Option<Text> = std.process.arg(0);
    var p: Text = "";
    match move arg { Some(s) => { p = move s; }, None => { return 3; }, }
    match run(&p) { Ok(c) => { return c; }, Err(_e) => { return 4; }, }
}
L001
"$tmp/l001c" emit "$tmp/alloc_fail.l001" --kind c >"$tmp/alloc_fail.c"
l001_native_cc -std=c17 -O0 -DL001_TEST_FILE_FAIL_ALLOC "$tmp/alloc_fail.c" -o "$tmp/alloc_fail"
printf 'hello' >"$tmp/alloc_input.bin"
"$tmp/alloc_fail" "$tmp/alloc_input.bin"
count=$((count + 1))

# 4. Scoped C-FFI scalar array views project (debug + release + header check).
ffi_proj="$root/tests/fixtures/native_resources/ffi_views_project"
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$ffi_proj" -o "$tmp/ffi-views-$profile" --cc "$cc" "${flags[@]}"
    "$tmp/ffi-views-$profile"
    rg -Fq 'l001_slice_const_f64' "$tmp/ffi-views-$profile.units/l001_modules.h"
    rg -Fq 'l001_slice_mut_f64' "$tmp/ffi-views-$profile.units/l001_modules.h"
    count=$((count + 1))
done

# 5. ASan/UBSan checks (debug -O0 and release -O2) for streaming File and C-FFI views.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/native_resources/stream_fs.l001" --kind c >"$tmp/stream_fs.c"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/stream_fs.c" -o "$tmp/stream-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/stream-asan$opt" "$tmp/stream-asan$opt.bin"
        count=$((count + 1))
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined \
            -I"$tmp/ffi-views-debug.units" -I"$ffi_proj/native" \
            "$tmp/ffi-views-debug.c" "$ffi_proj/native/views.c" -lm -o "$tmp/ffi-views-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/ffi-views-asan$opt"
        count=$((count + 1))
    done
fi

# 6. Negative compile-time diagnostics (ownership, non-cloneable handle, effects, FFI safety).
expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" >"$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "$cc" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" || {
        echo "expected diagnostic: $fragment" >&2
        sed -n '1,10p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error "use after move of 'f'" \
    'fn bad(f: File) -> Result<Unit, IoError> !{io} { std.fs.close(move f)?; return std.fs.close(move f); } fn main() -> I32 { return 0; }'
expect_error "borrow of moved value 'f'" \
    'fn bad(p: &Text) -> Result<Unit, IoError> !{io} { var f: File = std.fs.open_read(p)?; std.fs.close(move f)?; return std.fs.flush(&mut f); } fn main() -> I32 { return 0; }'
expect_error 'File is a reserved standard type' \
    'record File { x: I32 } fn main() -> I32 { return 0; }'
expect_error 'Array element type is not cloneable (contains native handle)' \
    'fn bad(files: &Array<File>) -> Array<File> { return std.array.clone(files); } fn main() -> I32 { return 0; }'
expect_error "must declare 'io'" \
    'fn bad(p: &Text) -> Result<File, IoError> { return std.fs.open_read(p); } fn main() -> I32 { return 0; }'
expect_error 'L001-FFI-001' \
    'extern "C" fn bad(f: File) -> I32 !{ffi}; fn main() -> I32 { return 0; }'
expect_error 'L001-FFI-001' \
    'extern "C" fn bad(xs: &Array<Text>) -> I32 !{ffi}; fn main() -> I32 { return 0; }'
expect_error 'L001-FFI-001' \
    'extern "C" fn bad(xs: &Array<Unit>) -> I32 !{ffi}; fn main() -> I32 { return 0; }'
expect_error 'L001-FFI-001' \
    'extern "C" fn bad() -> &Array<F64> !{ffi}; fn main() -> I32 { return 0; }'
expect_error 'overlapping borrow of root' \
    'extern "C" fn axpy(x: &Array<F64>, y: &mut Array<F64>) -> Unit !{ffi}; fn main() -> I32 !{ffi} { var xs: Array<F64> = [1.0]; axpy(&xs, &mut xs); return 0; }'

echo 'M01 owned File handles, streaming std.fs, scoped C-FFI scalar array views, and sanitizer checks passed'
echo "L001_CASES=$count"
