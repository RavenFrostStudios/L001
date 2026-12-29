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

# 1. Debug and release builds verified against independent Python central finite-difference oracle.
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$root/tests/fixtures/tensor_autodiff/ops_and_grad.l001" \
        -o "$tmp/ops-$profile" --cc "$cc" "${flags[@]}"
    "$tmp/ops-$profile" >"$tmp/out-$profile"
    oracle_out="$(python3 "$root/tests/tensor_autodiff.py" <"$tmp/out-$profile")"
    [[ "$oracle_out" =~ ^ORACLE_CASES=([1-9][0-9]*)$ ]] || { echo "$oracle_out" >&2; exit 1; }
    count=$((count + BASH_REMATCH[1]))

    "$tmp/l001c" build "$root/tests/fixtures/tensor_autodiff/training_edges.l001" \
        -o "$tmp/edges-$profile" --cc "$cc" "${flags[@]}"
    "$tmp/edges-$profile"
    count=$((count + 9))
done

# 2. ASan/UBSan leak and UB verification at -O0 and -O2 (ops_and_grad and training_edges).
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/tensor_autodiff/ops_and_grad.l001" --kind c >"$tmp/ops.c"
    "$tmp/l001c" emit "$root/tests/fixtures/tensor_autodiff/training_edges.l001" --kind c >"$tmp/edges.c"
    for opt in -O0 -O2; do
        l001_native_cc -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/ops.c" -lm -o "$tmp/ops-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/ops-asan$opt" >"$tmp/out-asan$opt"
        python3 "$root/tests/tensor_autodiff.py" <"$tmp/out-asan$opt" >/dev/null
        count=$((count + 1))

        l001_native_cc -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/edges.c" -lm -o "$tmp/edges-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/edges-asan$opt"
        count=$((count + 1))
    done
fi

# 3. Allocation failure fault injection returns TensorError.OutOfMemory cleanly.
cat >"$tmp/oom.l001" <<'L001'
module oom;
fn main() -> I32 {
    let r: Result<Tensor, TensorError> = std.tensor.from_f64(2, 2, &[1.0, 2.0, 3.0, 4.0], false);
    match move r {
        Ok(_t) => { return 1; },
        Err(e) => {
            match e {
                TensorError.OutOfMemory => { return 0; },
                _ => { return 2; },
            }
        },
    }
}
L001
"$tmp/l001c" emit "$tmp/oom.l001" --kind c >"$tmp/oom.c"
l001_native_cc -std=c17 -O0 -DL001_TEST_TENSOR_FAIL_ALLOC "$tmp/oom.c" -lm -o "$tmp/oom"
"$tmp/oom"
count=$((count + 1))

# 4. Compile-time ownership, non-cloneable handle, reserved name, and FFI rejections.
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

expect_error 'Tensor is a reserved standard type' \
    'record Tensor { x: I32 } fn main() -> I32 { return 0; }'
expect_error 'TensorError is a reserved standard type' \
    'enum TensorError { A } fn main() -> I32 { return 0; }'
expect_error 'Array element type is not cloneable (contains native handle)' \
    'fn bad(ts: &Array<Tensor>) -> Array<Tensor> { return std.array.clone(ts); } fn main() -> I32 { return 0; }'
expect_error 'L001-FFI-001' \
    'extern "C" fn bad(t: Tensor) -> I32 !{ffi}; fn main() -> I32 { return 0; }'
expect_error "borrow of moved value 't'" \
    'fn bad(t: Tensor) -> USize { let u: Tensor = move t; return std.tensor.rows(&t) + std.tensor.rows(&u); } fn main() -> I32 { return 0; }'
expect_error 'overlapping borrow of root' \
    'fn both(a: &mut Tensor, b: &Tensor) -> Unit { return; } fn bad(t: &mut Tensor) -> Unit { both(t, t); return; } fn main() -> I32 { return 0; }'

echo 'M02-M03 in-repo C17 CPU Tensor ops, reverse-mode autodiff, finite-difference oracle, and sanitizer checks passed'
echo "L001_CASES=$count"
