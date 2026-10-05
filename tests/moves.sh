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

run_case() {
    local expected="$1" source="$2" profile executable status
    printf '%s\n' "$source" > "$tmp/probe.l001"
    for profile in debug release; do
        executable="$tmp/probe-$profile"
        local flags=()
        [[ "$profile" == release ]] && flags+=(--release)
        "$tmp/l001c" build "$tmp/probe.l001" -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        status=0
        "$executable" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
            echo "move ($profile): expected $expected, got $status" >&2
            sed -n '1,6p' "$tmp/stderr" >&2
            exit 1
        }
        count=$((count + 1))
    done
}

run_case 7 "$(<"$root/tests/fixtures/moves/smoke.l001")"
run_case 3 'module moves;
fn take(value: Text) -> I32 { return 3; }
fn main() -> I32 { return take("fresh"); }'
run_case 8 'module moves;
record Item { text: Text, count: I32 }
fn take(value: Item) -> I32 { return value.count; }
fn main() -> I32 { let item: Item = Item { text: "owned", count: 8 };
    return take(move item); }'
run_case 6 'module moves;
fn consume(value: Text) -> I32 { return 6; }
fn main() -> I32 { var value: Text = "first";
    if true { let taken: Text = move value; value = "again"; }
    else { let taken: Text = move value; value = "other"; }
    return consume(move value); }'
run_case 5 'module moves;
fn consume(value: Text) -> I32 { return 5; }
fn main() -> I32 { let value: Text = "first";
    if true { return consume(move value); }
    return consume(move value); }'
run_case 3 'module moves;
fn main() -> I32 { var value: Text = "first";
    for i in 0 .. 3 { let taken: Text = move value; value = "again"; }
    let last: Text = move value; return 3; }'
run_case 2 'module moves;
fn main() -> I32 { var value: Text = "first"; var count: I32 = 0;
    while count < 2 { let taken: Text = move value; value = "again";
        count = count + 1; }
    let last: Text = move value; return count; }'
run_case 14 'module moves;
fn main() -> I32 { let value: I32 = 7; let copy: I32 = move value;
    return value + copy; }'
run_case 7 'module moves;
record Item { text: Text, count: I32 }
fn make() -> Item { return Item { text: "owned", count: 7 }; }
fn take(value: Item) -> I32 { return value.count; }
fn main() -> I32 { let item: Item = make(); return take(move item); }'
run_case 4 'module moves;
fn consume(value: Text) -> I32 { return 4; }
fn main() -> I32 { var value: Text = "first";
    if true { let taken: Text = move value; }
    value = "again"; return consume(move value); }'
run_case 9 'module moves;
record Item { text: Text, count: I32 }
fn main() -> I32 { let item: Item = Item { text: "owned", count: 9 };
    let count: I32 = item.count; let moved: Item = move item; return count; }'

"$tmp/l001c" emit "$root/tests/fixtures/moves/smoke.l001" > "$tmp/moves.c"
rg -q 'typedef struct \{ const unsigned char \*data; size_t length; l001_text_owner \*owner; \} l001_text;' "$tmp/moves.c"
rg -q 'l001_text\)\{\(const unsigned char\*\).*NULL\}' "$tmp/moves.c"
rg -q 'l001_text_owner \*owner = .*malloc\(' "$tmp/moves.c"
l001_native_cc -std=c17 -O1 -fsanitize=undefined -fno-sanitize-recover=all "$tmp/moves.c" -o "$tmp/moves-ubsan"
status=0
"$tmp/moves-ubsan" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
[[ "$status" -eq 7 && ! -s "$tmp/stderr" ]]
count=$((count + 1))
l001_native_cc -std=c17 -O1 -DL001_TEST_TEXT_ALLOC_TRACE "$tmp/moves.c" -o "$tmp/moves-literal-trace"
status=0
"$tmp/moves-literal-trace" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
[[ "$status" -eq 7 && ! -s "$tmp/stderr" ]]
count=$((count + 1))

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/stderr" &&
        [[ "$(<"$tmp/stderr")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected move diagnostic: $fragment" >&2
        sed -n '1,6p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error "use after move of 'value'" 'fn main() -> I32 {
    let value: Text = "a"; let taken: Text = move value;
    let again: Text = move value; return 0; }'
expect_error "owned value 'value' requires explicit move" 'fn main() -> I32 {
    let value: Text = "a"; let taken: Text = value; return 0; }'
expect_error "owned value 'value' requires explicit move" 'fn consume(value: Text) -> I32 { return 0; }
fn main() -> I32 { let value: Text = "a"; return consume(value); }'
expect_error "use after move of 'value'" 'fn pair(first: Text, second: Text) -> I32 { return 0; }
fn main() -> I32 { let value: Text = "a";
    return pair(move value, move value); }'
expect_error "owned value 'value' requires explicit move" 'fn keep(value: Text) -> Text { return value; }
fn main() -> I32 { return 0; }'
expect_error "use after move of 'value'" 'fn main() -> I32 {
    let value: Text = "a"; let first: Text = move value;
    let second: Text = move value; return 0; }'
expect_error "use after move of 'value'" 'fn main() -> I32 {
    let value: Text = "a";
    if true { let taken: Text = move value; }
    let again: Text = move value; return 0; }'
expect_error "use after move of 'value'" 'fn main() -> I32 {
    let value: Text = "a";
    if true { let taken: Text = move value; }
    else { let other: Text = move value; }
    let again: Text = move value; return 0; }'
expect_error "use after move of 'value'" 'fn main() -> I32 {
    let value: Text = "a";
    for i in 0 .. 2 { let taken: Text = move value; }
    return 0; }'
expect_error "use after move of 'value'" 'fn main() -> I32 {
    let value: Text = "a"; var count: I32 = 0;
    while count < 2 { let taken: Text = move value; count = count + 1; }
    return 0; }'
expect_error "use after move of 'value'" 'fn main() -> I32 {
    let value: Text = "a";
    for i in 0 .. 1 { let taken: Text = move value; }
    let after: Text = move value; return 0; }'
expect_error "use after move of 'value'" 'fn main() -> I32 {
    let value: Text = "a";
    for i in 0 .. 2 { let taken: Text = move value; continue; }
    return 0; }'
expect_error "use after move of 'value'" 'fn main() -> I32 {
    let value: Text = "a";
    for i in 0 .. 2 { let taken: Text = move value; break; }
    let after: Text = move value; return 0; }'
expect_error 'partial record moves are not supported' 'record Item { text: Text, count: I32 }
fn main() -> I32 { let item: Item = Item { text: "a", count: 1 };
    let part: Text = move item.text; return 0; }'
expect_error 'partial record moves are not supported' 'record Item { text: Text, count: I32 }
fn main() -> I32 { let item: Item = Item { text: "a", count: 1 };
    let part: Text = item.text; return 0; }'
run_case 0 'module moves;
fn main() -> I32 {
    var value: Text = "a"; value = "b"; return 0; }'
expect_error 'move requires a local or parameter place' 'fn main() -> I32 {
    let value: Text = move "a"; return 0; }'
expect_error 'partial record moves are not supported' 'record Item { text: Text, count: I32 }
fn main() -> I32 { let item: Item = Item { text: "a", count: 1 };
    let part: I32 = move item.count; return part; }'
expect_error "use after move of 'value'" 'record Item { text: Text, count: I32 }
fn main() -> I32 { let value: Item = Item { text: "a", count: 1 };
    let taken: Item = move value; return value.count; }'
expect_error "requires consuming 'match move'" 'fn main() -> I32 {
    let value: Option<Text> = Some("a");
    match value { Some(_) => { return 0; }, None => { return 1; }, } }'

echo 'owned move and availability checks passed'
echo "L001_CASES=$count"
