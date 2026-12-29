#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"

root="$(cd "$(dirname "$0")/.." && pwd)"
fixtures="$root/tests/fixtures/m2_matrix"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

bash "$(dirname "$0")/build_compiler.sh" "$tmp/l001c"
count=0

run_positive() {
    local name="$1" profile="$2" expected_trace="$3" status=0 optimize=-O0
    local flags=() binary="$tmp/$name-$profile"
    if [[ "$profile" == release ]]; then flags+=(--release); optimize=-O2; fi
    "$tmp/l001c" build "$fixtures/$name.l001" -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    "$binary" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 0 && ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
        echo "M2 matrix $name ($profile): unexpected output or exit $status" >&2
        sed -n '1,12p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))

    if [[ "$expected_trace" != - ]]; then
        l001_native_cc -std=c17 "$optimize" -DL001_TEST_DROP_TRACE "$binary.c" -o "$tmp/traced"
        status=0
        "$tmp/traced" >"$tmp/out" 2>"$tmp/err" || status=$?
        [[ "$status" -eq 0 && ! -s "$tmp/out" && "$(<"$tmp/err")" == "$expected_trace" ]] || {
            echo "M2 matrix $name ($profile): wrong drop trace or exit $status" >&2
            sed -n '1,30p' "$tmp/err" >&2
            exit 1
        }
        count=$((count + 1))
    fi
}

run_trap() {
    local name="$1" profile="$2" expected="$3" status=0
    local flags=() binary="$tmp/$name-$profile"
    [[ "$profile" == release ]] && flags+=(--release)
    "$tmp/l001c" build "$fixtures/$name.l001" -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    "$binary" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 101 && ! -s "$tmp/out" && "$(<"$tmp/err")" == "$expected" ]] || {
        echo "M2 matrix $name ($profile): wrong trap or exit $status" >&2
        sed -n '1,12p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

run_text_trace() {
    local profile="$1" optimize=-O0 status=0 i
    [[ "$profile" == release ]] && optimize=-O2
    l001_native_cc -std=c17 "$optimize" -DL001_TEST_DROP_TRACE \
        "$tmp/text_paths-$profile.c" -o "$tmp/text-traced"
    "$tmp/text-traced" >"$tmp/out" 2>"$tmp/err" || status=$?
    for ((i = 0; i < 4; i++)); do
        printf 'drop:\303\251\360\237\230\200\0Z\n'
    done >"$tmp/expected-text-trace"
    [[ "$status" -eq 0 && ! -s "$tmp/out" ]] &&
        cmp -s "$tmp/expected-text-trace" "$tmp/err" || {
        echo "M2 matrix text_paths ($profile): wrong byte-exact Text drop trace or exit $status" >&2
        od -An -tx1 "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

for profile in debug release; do
    run_positive records_calls "$profile" -
    run_positive borrow_paths "$profile" -
    run_positive array_paths "$profile" -
    run_positive text_paths "$profile" -
    run_text_trace "$profile"
    run_positive owned_paths "$profile" $'drop:yes\ndrop:yes\ndrop:unused\ndrop:start\ndrop:next\ndrop:start\ndrop:other'
    run_positive error_paths "$profile" $'drop:inner\ndrop:outer\ndrop:payload\ndrop:inner\ndrop:payload\ndrop:inner\ndrop:outer\ndrop:failure'
    run_trap empty_oob "$profile" 'L001 runtime trap at source line 4'
    run_trap full_oob "$profile" 'L001 runtime trap at source line 4'
    run_trap order_trap "$profile" 'L001 runtime trap at source line 3: first field'
    run_trap argument_trap "$profile" 'L001 runtime trap at source line 2: first argument'
done

expect_error() {
    local name="$1" expected="$2" status=0
    local binary="$tmp/rejected-$name"
    "$tmp/l001c" build "$fixtures/$name.l001" -o "$binary" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$binary" && ! -e "$binary.c" ]] &&
        rg -Fq "$expected" "$tmp/err" &&
        [[ "$(<"$tmp/err")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "M2 matrix $name: expected source diagnostic: $expected" >&2
        sed -n '1,12p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error branch_join_move "use after move of 'value'"
expect_error loop_carried_move "use after move of 'value'"
expect_error alias_direct "overlapping borrow of root 'value'"
expect_error alias_later "overlapping borrow of root 'value'"
expect_error move_after_borrow "move overlaps active borrow of root 'value'"
expect_error reallocate_after_borrow "overlapping borrow of root 'values'"
expect_error partial_record_move 'partial record moves are not supported'
expect_error borrow_escape 'borrow cannot escape through a return type'
expect_error result_error_type 'exact same Result error type'
expect_error discard_result 'Result value must be handled'
expect_error nonexhaustive_enum 'nonexhaustive enum match'
"$tmp/l001c" build "$root/tests/fixtures/m2_matrix/array_owned_element.l001" \
    -o "$tmp/array-owned-element" --cc "${L001_TEST_CC:-gcc}"
"$tmp/array-owned-element"
count=$((count + 1))
expect_error unsupported_contract 'unsupported syntax: requires'
"$tmp/l001c" check "$root/tests/fixtures/m2_matrix/unsupported_test.l001"
"$tmp/l001c" test "$root/tests/fixtures/m2_matrix/unsupported_test.l001" --cc "${L001_TEST_CC:-gcc}"
count=$((count + 1))

echo 'M2 local ownership matrix passed (external sanitizer evidence tracked separately)'
echo "L001_CASES=$count"
