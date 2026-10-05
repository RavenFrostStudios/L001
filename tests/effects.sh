#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
fixtures="$root/tests/fixtures/effects"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

bash "$(dirname "$0")/build_compiler.sh" "$tmp/l001c"
c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic \
    "$root/tests/effects.cpp" "$root/compiler/source.cpp" \
    "$root/compiler/lexer.cpp" "$root/compiler/parser.cpp" \
    "$root/compiler/semantic.cpp" -o "$tmp/hir-effects"

count=0
for fixture in pure_cost recursive pure_recursive combined; do
    for profile in debug release; do
        flags=()
        [[ "$profile" == release ]] && flags+=(--release)
        "$tmp/l001c" build "$fixtures/$fixture.l001" -o "$tmp/$fixture-$profile" \
            --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        "$tmp/$fixture-$profile"
        count=$((count + 1))
    done
done
for profile in debug release; do
    flags=()
    [[ "$profile" == release ]] && flags+=(--release)
    "$tmp/l001c" build "$fixtures/multi_ok/src/main.l001" -o "$tmp/multi-$profile" \
        --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    "$tmp/multi-$profile"
    count=$((count + 1))
    "$tmp/l001c" build "$fixtures/pure_trap.l001" -o "$tmp/trap-$profile" \
        --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    status=0
    "$tmp/trap-$profile" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 101 ]] && rg -q 'L001 runtime trap' "$tmp/err"
    count=$((count + 1))
done

"$tmp/l001c" check "$fixtures/pure_cost.l001" --dump-hir >"$tmp/pure.hir"
rg -q 'function @.*pure_cost.*declared_effects=\{\} inferred_effects=\{\} local_allocates=1 local_mutates=1 local_traps=1' "$tmp/pure.hir"
count=$((count + 1))
"$tmp/l001c" check "$fixtures/recursive.l001" --dump-hir >"$tmp/recursive.hir"
rg -q 'function @.*left.*inferred_effects=\{io\}' "$tmp/recursive.hir"
rg -q 'function @.*right.*inferred_effects=\{io\}' "$tmp/recursive.hir"
count=$((count + 1))
"$tmp/l001c" check "$fixtures/pure_recursive.l001" --dump-hir >"$tmp/pure-recursive.hir"
rg -q 'function @.*even.*inferred_effects=\{\}' "$tmp/pure-recursive.hir"
rg -q 'function @.*odd.*inferred_effects=\{\}' "$tmp/pure-recursive.hir"
count=$((count + 1))

expect_error() {
    local fixture="$1" code="$2" fragment="$3" status=0
    "$tmp/l001c" build "$fixtures/$fixture.l001" -o "$tmp/rejected-$fixture" \
        --cc "${L001_TEST_CC:-gcc}" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/rejected-$fixture" &&
       ! -e "$tmp/rejected-$fixture.c" ]] &&
        rg -Fq "$code" "$tmp/err" && rg -Fq "$fragment" "$tmp/err" &&
        rg -q ':[1-9][0-9]*:[1-9][0-9]*: error' "$tmp/err" || {
        echo "effect fixture failed: $fixture" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}
expect_error missing_direct L001-EFFECT-002 "must declare 'io'"
expect_error missing_recursive L001-EFFECT-002 "must declare 'io'"
expect_error fake_purity L001-EFFECT-002 "must declare 'ffi'"
expect_error unknown L001-EFFECT-001 "unknown effect 'network'"
expect_error duplicate L001-EFFECT-001 "duplicate effect 'io'"
expect_error extern_missing L001-EFFECT-002 'extern declaration requires ffi'
expect_error io_primitive L001-EFFECT-002 "must declare 'io'"
status=0
"$tmp/l001c" build "$fixtures/multi_missing/src/main.l001" \
    -o "$tmp/rejected-multi" --cc "${L001_TEST_CC:-gcc}" >"$tmp/out" 2>"$tmp/err" || status=$?
[[ "$status" -eq 1 && ! -e "$tmp/rejected-multi" && ! -e "$tmp/rejected-multi.c" ]] &&
    rg -Fq 'L001-EFFECT-002' "$tmp/err" &&
    rg -Fq "must declare 'io'" "$tmp/err" &&
    rg -q 'main.l001:[1-9][0-9]*:[1-9][0-9]*: error' "$tmp/err"
count=$((count + 1))

hir_cases="$("$tmp/hir-effects")"
[[ "$hir_cases" == L001_CASES=3 ]]
count=$((count + 3))
echo 'transitive external effects, local costs, and FFI trust checks passed'
echo "L001_CASES=$count"
