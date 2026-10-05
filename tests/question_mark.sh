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
    flags=()
    optimize=-O0
    if [[ "$profile" == release ]]; then flags+=(--release); optimize=-O2; fi
    for fixture in owned_match propagate discard owned_transfer wildcard copy_question record_cleanup grouped_question heap_owned match_loop_exit inflight_argument inflight_record inflight_control; do
        binary="$tmp/$fixture-$profile"
        "$tmp/l001c" build "$root/tests/fixtures/question_mark/$fixture.l001" \
            -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        l001_native_cc -std=c17 "$optimize" -DL001_TEST_DROP_TRACE "$binary.c" -o "$tmp/traced"
        status=0
        "$tmp/traced" >"$tmp/out" 2>"$tmp/err" || status=$?
        case "$fixture" in
            owned_match) expected=$'drop:yes\ndrop:unused\ndrop:right\ndrop:left' ;;
            propagate) expected=$'drop:payload\ndrop:local\ndrop:local\ndrop:failure' ;;
            discard) expected='drop:discarded' ;;
            owned_transfer) expected='drop:held' ;;
            wildcard) expected=$'drop:yes\ndrop:wildcard' ;;
            copy_question) expected='' ;;
            record_cleanup) expected=$'drop:tail\ndrop:error' ;;
            grouped_question) expected='drop:grouped' ;;
            heap_owned) expected=$'drop:b\ndrop:a\ndrop:b\ndrop:a\ndrop:b\ndrop:a\ndrop:ab\ndrop:ab\ndrop:ab' ;;
            match_loop_exit) expected=$'drop:tick\ndrop:tick' ;;
            inflight_argument) expected=$'drop:xx\ndrop:x\ndrop:xx\ndrop:x\ndrop:fail' ;;
            inflight_record) expected=$'drop:field\ndrop:field\ndrop:fail' ;;
            inflight_control) expected=$'drop:loop-fail\ndrop:index-fail' ;;
        esac
        [[ "$status" -eq 0 && ! -s "$tmp/out" && "$(<"$tmp/err")" == "$expected" ]] || {
            echo "Result $fixture ($profile): wrong status or drop trace ($status)" >&2
            sed -n '1,12p' "$tmp/err" >&2
            exit 1
        }
        count=$((count + 1))
    done
    for fixture in owned_match propagate record_cleanup heap_owned inflight_argument inflight_record inflight_control; do
        l001_native_cc -std=c17 "$optimize" -fsanitize=address,undefined -fno-sanitize-recover=all \
            "$tmp/$fixture-$profile.c" -o "$tmp/sanitized"
        "$tmp/sanitized" >"$tmp/out" 2>"$tmp/err"
        [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
            echo "Result $fixture ($profile): sanitizer output" >&2
            sed -n '1,12p' "$tmp/err" >&2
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
        echo "expected Result diagnostic: $fragment" >&2
        printf '%s\n' "$source" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error "exact same Result error type" 'fn f() -> Result<I32, Bool> {
    let outcome: Result<I32, I32> = Ok(1); let value: I32 = outcome?; return Ok(value); }
fn main() -> I32 { return 0; }'
expect_error "postfix '?' requires Result<T,E>" 'fn f() -> Result<I32, I32> {
    let value: I32 = 1; return Ok(value?); }
fn main() -> I32 { return 0; }'
expect_error "Result-returning function" 'fn f() -> I32 {
    let outcome: Result<I32, I32> = Ok(1); return outcome?; }
fn main() -> I32 { return 0; }'
expect_error "owned extraction from a borrowed value" 'fn f(value: &Option<Text>) -> I32 {
    match move value { Some(text) => { return 1; }, None => { return 0; }, } }
fn main() -> I32 { return 0; }'
expect_error "owned extraction from a borrowed value" 'fn f(value: &Result<I32, Text>) -> Result<I32, Text> {
    let number: I32 = value?; return Ok(number); }
fn main() -> I32 { return 0; }'
expect_error "requires consuming 'match move'" 'fn main() -> I32 {
    let value: Option<Text> = Some("x");
    match value { Some(_) => { return 0; }, None => { return 1; }, } }'
expect_error "Result value must be handled" 'fn make() -> Result<I32, I32> { return Ok(1); }
fn main() -> I32 { make(); return 0; }'
expect_error "Result value must be handled" 'fn main() -> I32 {
    let value: Result<I32, I32> = Ok(1); move value; return 0; }'
expect_error "nonempty quoted reason" 'fn main() -> I32 {
    let value: Result<I32, I32> = Ok(1);
    std.discard_result(value, ""); return 0; }'
expect_error "requires Result<T,E>" 'fn main() -> I32 {
    std.discard_result(1, "reason"); return 0; }'
expect_error "requires explicit move" 'fn main() -> I32 {
    let value: Result<Text, I32> = Ok("x");
    std.discard_result(value, "reason"); return 0; }'
expect_error "use after move" 'fn main() -> I32 {
    let value: Option<Text> = Some("x");
    match move value { Some(_) => {}, None => {}, }
    match move value { Some(_) => { return 1; }, None => { return 0; }, } }'
expect_error "use after move" 'fn f() -> Result<Text, I32> {
    let value: Result<Text, I32> = Ok("x"); let payload: Text = value?;
    return move value; }
fn main() -> I32 { return 0; }'
expect_error "partial record moves" 'record Holder { value: Option<Text> }
fn main() -> I32 {
    let holder: Holder = Holder { value: Some("x") };
    match move holder.value { Some(_) => { return 0; }, None => { return 1; }, } }'

echo 'owned consuming match, Result propagation, discard, and cleanup checks passed'
echo "L001_CASES=$count"
