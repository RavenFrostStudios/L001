#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
count=0

for profile in debug release; do
    flags=()
    optimize=-O0
    if [[ "$profile" == release ]]; then flags+=(--release); optimize=-O2; fi
    for fixture in unicode_nul invalid_bytes empty propagate; do
        binary="$tmp/$fixture-$profile"
        "$tmp/l001c" build "$root/tests/fixtures/std_text/$fixture.l001" \
            -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        status=0
        "$binary" >"$tmp/out" 2>"$tmp/err" || status=$?
        [[ "$status" -eq 0 && ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
            echo "std.text $fixture ($profile): unexpected result $status" >&2
            sed -n '1,8p' "$tmp/err" >&2
            exit 1
        }
        count=$((count + 1))
        if [[ "$fixture" == unicode_nul || "$fixture" == invalid_bytes ]]; then
            l001_native_cc -std=c17 "$optimize" -DL001_TEST_TEXT_ALLOC_TRACE \
                "$binary.c" -o "$tmp/traced"
            "$tmp/traced" >"$tmp/out" 2>"$tmp/err"
            if [[ "$fixture" == unicode_nul ]]; then
                printf 'alloc:7\nalloc:8\nfree:8\nfree:7\n' >"$tmp/expected"
            else
                : >"$tmp/expected"
            fi
            cmp -s "$tmp/expected" "$tmp/err" && [[ ! -s "$tmp/out" ]] || {
                echo "std.text $fixture ($profile): allocation trace mismatch" >&2
                sed -n '1,8p' "$tmp/err" >&2
                exit 1
            }
            count=$((count + 1))
        fi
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
        echo "expected std.text diagnostic: $fragment" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'implicit conversion from Array<I8> to Array<U8>' \
    'fn main() -> I32 { let bytes: Array<I8> = [1]; let decoded = std.text.from_utf8(&bytes); return 0; }'
expect_error 'Text intrinsic argument count mismatch' \
    'fn main() -> I32 { let bytes: Array<U8> = [1]; let decoded = std.text.from_utf8(&bytes, &bytes); return 0; }'
expect_error 'implicit conversion from Array<U8> to &Array<U8>' \
    'fn main() -> I32 { let bytes: Array<U8> = [1]; let decoded = std.text.from_utf8(bytes); return 0; }'
expect_error 'Utf8Error is a reserved standard type' \
    'enum Utf8Error { Other } fn main() -> I32 { return 0; }'
expect_error 'unknown Text intrinsic' \
    'fn main() -> I32 { let value: Text = "a"; return std.text.char_at(&value, 0); }'

echo 'std.text UTF-8 conversion, Unicode/NUL, and signature checks passed'
echo "L001_CASES=$count"
