#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cc="${L001_TEST_CC:-gcc}"
count=0

bash "$root/tests/build_compiler.sh" "$tmp/l001c"

for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$root/tests/fixtures/option_try_and_extend/ops.l001" \
        -o "$tmp/ops-$profile" --cc "$cc" "${flags[@]}"
    "$tmp/ops-$profile"
    count=$((count + 1))
done

# ASan/UBSan leak and UB verification at -O0 and -O2.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/option_try_and_extend/ops.l001" --kind c >"$tmp/ops.c"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/ops.c" -lm -o "$tmp/ops-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$tmp/ops-asan$opt"
        count=$((count + 1))
    done
fi

# Formatter check
"$tmp/l001c" fmt "$root/tests/fixtures/option_try_and_extend/ops.l001" --check
count=$((count + 1))

# Negative diagnostics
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

expect_error "postfix '?' requires an Option-returning function" \
    'fn f() -> Result<I32, I32> { let o: Option<I32> = Some(1); let x: I32 = o?; return Ok(x); } fn main() -> I32 { return 0; }'
expect_error "postfix '?' requires a Result-returning function" \
    'fn f() -> Option<I32> { let r: Result<I32, I32> = Ok(1); let x: I32 = r?; return Some(x); } fn main() -> I32 { return 0; }'
expect_error "owned extraction from a borrowed value" \
    'fn f(o: &Option<Text>) -> Option<Text> { let s: Text = o?; return Some(move s); } fn main() -> I32 { return 0; }'
expect_error "use after move" \
    'fn f() -> Option<Text> { let o: Option<Text> = Some("a"); let _s: Text = o?; return move o; } fn main() -> I32 { return 0; }'
expect_error "overlapping borrow of root 'a'" \
    'fn main() -> I32 { var a: Array<I64> = [1, 2]; std.array.extend(&mut a, &a); return 0; }'
expect_error 'Array element type is not cloneable' \
    'fn f(dst: &mut Array<File>, src: &Array<File>) -> Unit { std.array.extend(dst, src); } fn main() -> I32 { return 0; }'
expect_error 'Array element type is not cloneable' \
    'fn f(dst: &mut Array<Tensor>, src: &Array<Tensor>) -> Unit { std.array.extend(dst, src); } fn main() -> I32 { return 0; }'

echo 'Option ? propagation, in-flight cleanup, std.array.extend, sanitizer, and diagnostic checks passed'
echo "L001_CASES=$count"
