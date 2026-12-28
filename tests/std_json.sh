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
    "$tmp/l001c" build "$root/tests/fixtures/std_json/ops.l001" \
        -o "$tmp/ops-$profile" --cc "$cc" "${flags[@]}"
    "$tmp/ops-$profile"
    count=$((count + 1))
done

"$tmp/l001c" emit "$root/tests/fixtures/std_json/ops.l001" --kind c >"$tmp/ops.c"
"$cc" -std=c17 -O2 -I"$tmp" "$root/tests/fixtures/std_json/cleanup_oom.c" -lm -o "$tmp/cleanup-oom"
oom_result="$("$tmp/cleanup-oom")"
[[ "$oom_result" =~ ^JSON_OOM_CASES=([1-9][0-9]*)$ ]]
count=$((count + BASH_REMATCH[1]))

# ASan/UBSan leak and UB verification at -O0 and -O2.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/ops.c" -lm -o "$tmp/ops-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$tmp/ops-asan$opt"
        count=$((count + 1))
    done
fi

# Formatter check
"$tmp/l001c" fmt "$root/tests/fixtures/std_json/ops.l001" --check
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

expect_error 'L001-FFI-001' \
    'extern "C" fn bad(j: Json) -> I32 !{ffi}; fn main() -> I32 { return 0; }'
expect_error 'Result value must be handled' \
    'fn main() -> I32 { std.json.parse(&"1"); return 0; }'
expect_error "owned enum requires consuming 'match move' extraction" \
    'fn main() -> I32 { let r = std.json.parse(&"1"); match r { Ok(_j) => {}, Err(_e) => {} } return 0; }'
expect_error 'nonexhaustive enum match' \
    'fn main() -> I32 { let j = std.json.null(); let _x: I32 = match std.json.kind(&j) { JsonKind.Null => 0 }; return 0; }'
expect_error 'unknown json intrinsic' \
    'fn main() -> I32 { let _x = std.json.bogus(); return 0; }'

echo 'std.json RFC 8259 parse/stringify, Array/Map interop, adversarial inputs, sanitizer, and diagnostic checks passed'
echo "L001_CASES=$count"
