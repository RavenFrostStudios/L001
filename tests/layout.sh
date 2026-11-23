#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$(dirname "$0")/build_compiler.sh" "$tmp/l001c"
count=0

for profile in debug release; do
    flags=() optimize=-O0
    if [[ "$profile" == release ]]; then flags+=(--release); optimize=-O2; fi
    "$tmp/l001c" build "$root/tests/fixtures/layout/aggregates.l001" \
        -o "$tmp/generated" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    "$tmp/generated" >"$tmp/out" 2>"$tmp/err"
    [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
        echo "layout generated program failed ($profile)" >&2
        exit 1
    }
    count=$((count + 1))

    rg -Fq 'target-specific private layout model: c17-pointer64-align8-v1' "$tmp/generated.c"
    rg -Fq 'Not a stable public ABI' "$tmp/generated.c"
    rg -Fq 'L001 enum payload offset mismatch' "$tmp/generated.c"
    rg -Fq 'L001 Array field offset mismatch' "$tmp/generated.c"
    rg -Fq 'L001 record field offset mismatch' "$tmp/generated.c"
    count=$((count + 1))

    array_type="$(rg -o -m1 'l001_array_[0-9]+' "$tmp/generated.c")"
    [[ "$array_type" =~ ^l001_array_[0-9]+$ ]]
    l001_native_cc -std=c17 "$optimize" \
        -DL001_ARRAY_TYPE="$array_type" -I "$tmp" \
        "$root/tests/fixtures/layout/layout_probe.c" -o "$tmp/layout-probe"
    "$tmp/layout-probe" >"$tmp/out" 2>"$tmp/err"
    [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
        echo "inactive enum payload probe failed ($profile)" >&2
        exit 1
    }
    count=$((count + 1))

    status=0
    "$tmp/layout-probe" invalid >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 101 && ! -s "$tmp/out" ]] &&
        rg -q '^L001 runtime trap at source line [1-9][0-9]*$' "$tmp/err" || {
        echo "invalid enum tag did not trap ($profile): $status" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
done

expect_error() {
    local fixture="$1" fragment="$2" status=0 binary="$tmp/rejected-$1"
    "$tmp/l001c" build "$root/tests/fixtures/layout/$fixture.l001" \
        -o "$binary" --cc "${L001_TEST_CC:-gcc}" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$binary" && ! -e "$binary.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" &&
        [[ "$(<"$tmp/err")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "layout $fixture: expected source-spanned rejection: $fragment" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error recursive_record "recursive inline record layout"
expect_error recursive_enum "recursive inline enum layout"
"$tmp/l001c" build "$root/tests/fixtures/layout/owned_array.l001" \
    -o "$tmp/owned-array" --cc "${L001_TEST_CC:-gcc}"
"$tmp/owned-array"
count=$((count + 1))

echo 'target-specific MIR/C layout and checked enum tag tests passed'
echo "L001_CASES=$count"
