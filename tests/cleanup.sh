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

trace_case() {
    local fixture="$1" expected_status="$2" expected_trace="$3"
    local profile executable traced status optimize actual
    for profile in debug release; do
        executable="$tmp/$fixture-$profile"
        local flags=()
        optimize=-O0
        if [[ "$profile" == release ]]; then flags+=(--release); optimize=-O2; fi
        "$tmp/l001c" build "$root/tests/fixtures/cleanup/$fixture.l001" \
            -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        status=0
        "$executable" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        [[ "$status" -eq "$expected_status" && ! -s "$tmp/stdout" && ! -s "$tmp/stderr" ]] || {
            echo "cleanup $fixture ($profile): untraced execution failed" >&2
            sed -n '1,8p' "$tmp/stderr" >&2
            exit 1
        }
        count=$((count + 1))

        traced="$tmp/$fixture-$profile-trace"
        l001_native_cc -std=c17 "$optimize" -DL001_TEST_DROP_TRACE "$executable.c" -o "$traced"
        status=0
        "$traced" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        actual="$(<"$tmp/stderr")"
        [[ "$status" -eq "$expected_status" && ! -s "$tmp/stdout" && "$actual" == "$expected_trace" ]] || {
            echo "cleanup $fixture ($profile): wrong destructor trace or exit ($status)" >&2
            sed -n '1,12p' "$tmp/stderr" >&2
            exit 1
        }
        count=$((count + 1))
    done
}

trace_case reverse 0 $'drop:second\ndrop:first'
trace_case block 0 $'drop:inner\ndrop:outer'
trace_case nested_record 0 $'drop:tail\ndrop:second\ndrop:first\ndrop:head'
trace_case branch 0 $'drop:one\ndrop:one'
trace_case if_owned 0 $'drop:a\ndrop:a\ndrop:b'
trace_case early_return 3 $'drop:inner\ndrop:outer\ndrop:outer'
trace_case loop 2 $'drop:body\ndrop:body\ndrop:outer'
trace_case loop_return 3 $'drop:body\ndrop:outer\ndrop:body\ndrop:outer'
trace_case loop_move 0 $'drop:start\ndrop:next\ndrop:next\ndrop:next'
trace_case replace 2 $'drop:old\ndrop:new'
trace_case field_replace 0 $'drop:a\ndrop:b\ndrop:c'
trace_case borrow_replace 0 $'drop:old\ndrop:new'
trace_case borrow_temporary 1 'drop:temporary'
trace_case borrow_owned_parameter 1 'drop:parameter'
trace_case borrow_temporary_field 1 'drop:field'
trace_case transfer 3 'drop:transferred'
trace_case parameters 0 $'drop:second\ndrop:first'
trace_case discard 0 'drop:discard'

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/stderr" &&
        [[ "$(<"$tmp/stderr")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected cleanup diagnostic: $fragment" >&2
        sed -n '1,8p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error "use after move of 'value'" 'fn main() -> I32 {
    let value: Text = "a"; let moved: Text = move value;
    let again: Text = move value; return 0; }'
expect_error "requires explicit move" 'fn main() -> I32 {
    var value: Text = "a"; value = value; return 0; }'
expect_error "requires explicit move" 'fn take(value: Text) -> I32 { return 0; }
fn main() -> I32 { let value: Text = "a"; return take(value); }'
expect_error "partial record moves are not supported" 'record Box { text: Text }
fn main() -> I32 { let value: Box = Box { text: "a" };
    let taken: Text = move value.text; return 0; }'
expect_error "field assignment target moved during initializer" 'record Box { text: Text }
fn replace(value: Box) -> Text { return "new"; }
fn main() -> I32 { var value: Box = Box { text: "old" };
    value.text = replace(move value); return 0; }'

echo "owned cleanup, trace order, and exit checks passed"
echo "L001_CASES=$count"
