#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
count=0

for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    for fixture in empty duplicates_i64 u64 growth copy_payload; do
        binary="$tmp/$fixture-$profile"
        "$tmp/l001c" build "$root/tests/fixtures/std_array/$fixture.l001" \
            -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        status=0
        "$binary" >"$tmp/out" 2>"$tmp/err" || status=$?
        [[ "$status" -eq 0 && ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
            echo "std.array $fixture ($profile): unexpected result $status" >&2
            sed -n '1,8p' "$tmp/err" >&2
            exit 1
        }
        count=$((count + 1))
    done
done

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" >"$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" &&
        [[ "$(<"$tmp/err")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected std.array diagnostic: $fragment" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'std.array.sort supports only Array<I64> and Array<U64>' \
    'fn main() -> I32 { var values: Array<F64> = [1.0]; std.array.sort(&mut values); return 0; }'
expect_error 'std.array.sort supports only Array<I64> and Array<U64>' \
    'fn main() -> I32 { var values: Array<I32> = [1]; std.array.sort(&mut values); return 0; }'
expect_error 'mutable borrow requires an initialized mutable place' \
    'fn main() -> I32 { let values: Array<I64> = [1]; std.array.pop(&mut values); return 0; }'
expect_error 'Array intrinsic argument count mismatch' \
    'fn main() -> I32 { var values: Array<I64> = [1]; std.array.pop(&mut values, 2); return 0; }'

echo 'std.array pop, capacity, deep clone, and I64/U64 heapsort checks passed'
echo "L001_CASES=$count"
