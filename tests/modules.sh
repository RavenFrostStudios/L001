#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
fixtures="$root/tests/fixtures/modules"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

bash "$(dirname "$0")/build_compiler.sh" "$tmp/l001c"
count=0

for profile in debug release; do
    flags=()
    [[ "$profile" == release ]] && flags+=(--release)
    "$tmp/l001c" build "$fixtures/basic/src/main.l001" \
        -o "$tmp/basic-$profile" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    "$tmp/basic-$profile" >"$tmp/out" 2>"$tmp/err"
    [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
        echo "multi-file build failed ($profile)" >&2
        exit 1
    }
    count=$((count + 1))
done

"$tmp/l001c" check "$fixtures/basic/src/main.l001" --dump-interfaces >"$tmp/basic-interfaces"
[[ "$(wc -l <"$tmp/basic-interfaces")" -eq 4 ]] &&
    rg -q '^module app interface=[0-9a-f]{16}$' "$tmp/basic-interfaces" &&
    rg -q '^module app.calc interface=[0-9a-f]{16}$' "$tmp/basic-interfaces" &&
    rg -q '^module app.math interface=[0-9a-f]{16}$' "$tmp/basic-interfaces" &&
    rg -q '^module app.model interface=[0-9a-f]{16}$' "$tmp/basic-interfaces"
count=$((count + 1))

"$tmp/l001c" check "$fixtures/hash_a/src/main.l001" --dump-interfaces >"$tmp/hash-a"
"$tmp/l001c" check "$fixtures/hash_b/src/main.l001" --dump-interfaces >"$tmp/hash-b"
"$tmp/l001c" check "$fixtures/hash_c/src/main.l001" --dump-interfaces >"$tmp/hash-c"
cmp -s "$tmp/hash-a" "$tmp/hash-b"
! cmp -s "$tmp/hash-a" "$tmp/hash-c"
count=$((count + 2))

mkdir -p "$tmp/reordered/src/app"
cp "$fixtures/basic/src/app/model.l001" "$tmp/reordered/src/app/model.l001"
cp "$fixtures/basic/src/app/math.l001" "$tmp/reordered/src/app/math.l001"
cp "$fixtures/basic/src/app/calc.l001" "$tmp/reordered/src/app/calc.l001"
cp "$fixtures/basic/src/main.l001" "$tmp/reordered/src/main.l001"
"$tmp/l001c" check "$tmp/reordered/src/main.l001" --dump-interfaces >"$tmp/reordered-interfaces"
cmp -s "$tmp/basic-interfaces" "$tmp/reordered-interfaces"
count=$((count + 1))
"$tmp/l001c" emit "$fixtures/basic/src/main.l001" >"$tmp/basic.c"
"$tmp/l001c" emit "$tmp/reordered/src/main.l001" >"$tmp/reordered.c"
cmp -s "$tmp/basic.c" "$tmp/reordered.c"
count=$((count + 1))

expect_error() {
    local fixture="$1" code="$2" fragment="$3" status=0 binary="$tmp/rejected-$1"
    "$tmp/l001c" build "$fixtures/$fixture/src/main.l001" \
        -o "$binary" --cc "${L001_TEST_CC:-gcc}" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$binary" && ! -e "$binary.c" ]] &&
        rg -Fq "$code" "$tmp/err" && rg -Fq "$fragment" "$tmp/err" &&
        [[ "$(<"$tmp/err")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "module $fixture: expected $code $fragment" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error cycle L001-MOD-004 'cyclic module import'
expect_error missing L001-MOD-001 'missing module app.absent'
expect_error private L001-MOD-008 "private name 'secret'"
expect_error private_type L001-MOD-008 "private name 'Secret'"
expect_error private_leak L001-MOD-008 "public interface exposes private type 'Secret'"
expect_error path_mismatch L001-MOD-003 'module path/declaration mismatch'
expect_error case_collision L001-MOD-002 'case-fold module path collision'
expect_error no_import L001-MOD-006 "module 'app.math' is not imported"
expect_error missing_name L001-MOD-007 "unknown name 'absent'"
expect_error malformed_dependency L001-SYN "math.l001"

echo 'qualified module discovery, visibility, hashing, and diagnostic checks passed'
echo "L001_CASES=$count"
