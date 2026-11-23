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
    "$tmp/l001c" build "$root/tests/fixtures/match_expr/ops.l001" \
        -o "$tmp/ops-$profile" --cc "$cc" "${flags[@]}"
    "$tmp/ops-$profile"
    count=$((count + 1))
done

# ASan/UBSan leak and UB verification at -O0 and -O2.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/match_expr/ops.l001" --kind c >"$tmp/ops.c"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/ops.c" -o "$tmp/ops-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$tmp/ops-asan$opt"
        count=$((count + 1))
    done
fi

# Verify CST trivia-preserving formatter round-trips match expressions.
"$tmp/l001c" fmt "$root/tests/fixtures/match_expr/ops.l001" --check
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

expect_error "owned enum requires consuming 'match move' extraction" \
    'fn main() -> I32 { let o: Option<Text> = Some("a"); let _s: Text = match o { Some(v) => move v, None => "b" }; return 0; }'
expect_error 'nonexhaustive enum match' \
    'fn main() -> I32 { let o: Option<I32> = Some(1); let _x: I32 = match o { Some(v) => v }; return 0; }'
expect_error 'implicit conversion from Bool to I32' \
    'fn main() -> I32 { let _x: I32 = match true { true => 1, false => false }; return 0; }'
expect_error "use after move of 's'" \
    'fn main() -> I32 { let s: Text = "hi"; let _t: Text = match false { true => move s, false => "x" }; let _u: Text = move s; return 0; }'
expect_error 'borrow is only allowed as a call argument' \
    'fn main() -> I32 { let s: Text = "a"; let _x = match true { true => &s, false => &s }; return 0; }'
expect_error 'owned value requires a local place' \
    'fn bad(a: &Text, b: &Text) -> I32 { let _x = match true { true => a, false => b }; return 0; } fn main() -> I32 { return 0; }'

echo 'match expression Copy/owned extraction, cleanup, formatter, sanitizer, and diagnostic checks passed'
echo "L001_CASES=$count"
