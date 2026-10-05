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
    "$tmp/l001c" build "$root/tests/fixtures/filesystem/roundtrip.l001" \
        -o "$tmp/roundtrip-$profile" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    target="$tmp/roundtrip-$profile-é with space.bin"
    "$tmp/roundtrip-$profile" "$target" >"$tmp/out" 2>"$tmp/err"
    [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
        echo "filesystem round-trip ($profile): unexpected output" >&2
        exit 1
    }
    printf '\303\251\0Z' >"$tmp/expected"
    cmp -s "$target" "$tmp/expected" || {
        echo "filesystem round-trip ($profile): final bytes differ" >&2
        exit 1
    }
    count=$((count + 1))

    "$tmp/l001c" build "$root/tests/fixtures/filesystem/allocation_failure.l001" \
        -o "$tmp/alloc-$profile" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    l001_native_cc -std=c17 "$optimize" -DL001_TEST_TEXT_FAIL_ALLOC \
        "$tmp/alloc-$profile.c" -o "$tmp/alloc-fault-$profile"
    printf 'input' >"$tmp/input.txt"
    (
        cd "$tmp"
        "./alloc-fault-$profile" >"$tmp/out" 2>"$tmp/err"
    )
    [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
        echo "filesystem read_text allocation failure ($profile): not an IoError" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))

    "$tmp/l001c" build "$root/tests/fixtures/filesystem/errors.l001" \
        -o "$tmp/errors-$profile" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    mkdir -p "$tmp/directory-$profile"
    printf '\377\0' >"$tmp/invalid-$profile.bin"
    printf 'sentinel' >"$tmp/prefix-$profile"
    "$tmp/errors-$profile" "$tmp/missing-$profile" "$tmp/directory-$profile" \
        "$tmp/invalid-$profile.bin" "$tmp/prefix-$profile" >"$tmp/out" 2>"$tmp/err"
    [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] &&
        [[ "$(<"$tmp/prefix-$profile")" == sentinel ]] || {
        echo "filesystem errors ($profile): wrong Result or NUL truncation" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
done

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" >"$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" &&
        [[ "$(<"$tmp/err")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected filesystem diagnostic: $fragment" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error "must declare 'io'" \
    'fn main() -> I32 { let path: Text = "x"; let value = std.fs.read_text(&path); return 0; }'
expect_error "must declare 'io'" \
    'fn main() -> I32 { let path: Text = "x"; let value = std.fs.write_text(&path, &"x"); return 0; }'
expect_error 'filesystem intrinsic argument count mismatch' \
    'fn main() -> I32 !{io} { let path: Text = "x"; let value = std.fs.read_text(&path, &path); return 0; }'
expect_error 'implicit conversion from Array<I64> to Array<U8>' \
    'fn main() -> I32 !{io} { let path: Text = "x"; let bytes: Array<I64> = [1]; let value = std.fs.write_bytes(&path, &bytes); return 0; }'
expect_error 'IoError is a reserved standard type' \
    'record IoError { code: I64 } fn main() -> I32 { return 0; }'

echo 'filesystem byte/Text round-trips, typed errors, and io-effect checks passed'
echo "L001_CASES=$count"
