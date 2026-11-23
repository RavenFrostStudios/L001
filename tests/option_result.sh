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
    local expected="$1" source="$2" profile status executable
    printf '%s\n' "$source" > "$tmp/probe.l001"
    for profile in debug release; do
        executable="$tmp/probe-$profile"
        local flags=()
        [[ "$profile" == release ]] && flags+=(--release)
        "$tmp/l001c" build "$tmp/probe.l001" -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        status=0
        "$executable" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
            echo "Option/Result ($profile): expected $expected, got $status" >&2
            sed -n '1,6p' "$tmp/stderr" >&2
            exit 1
        }
        count=$((count + 1))
    done
}

run_case 23 "$(<"$root/tests/fixtures/option_result/smoke.l001")"
run_case 22 "$(<"$root/tests/fixtures/option_result/result.l001")"
run_case 7 "$(<"$root/tests/fixtures/option_result/nested.l001")"
run_case 5 'module sums;
fn make() -> Option<I32> { return Some(5); }
fn score(value: Option<I32>) -> I32 {
    match value { Some(x) => { return x; }, None => { return 0; }, }
}
fn main() -> I32 { return score(make()); }'
run_case 3 'module sums;
fn score(value: Result<I32, I32>) -> I32 {
    match value { Ok(x) => { return x; }, Err(e) => { return e; }, }
}
fn main() -> I32 { return score(Err(3)); }'
run_case 4 'module sums;
fn score(value: Option<I32>) -> I32 {
    match value { Some(x) => { return x; }, None => { return 0; }, }
}
fn main() -> I32 { let value: Option<I32> = Some(4); let copy: Option<I32> = value;
    return score(copy); }'
run_case 8 'module sums;
record Cell { value: I32 }
fn score(value: Option<Cell>) -> I32 {
    match value { Some(cell) => { return cell.value; }, None => { return 0; }, }
}
fn main() -> I32 { return score(Some(Cell { value: 8 })); }'
run_case 11 'module sums;
record Box { value: Result<I32, Bool> }
fn main() -> I32 { let box: Box = Box { value: Ok(11) };
    match box.value { Ok(x) => { return x; }, Err(_) => { return 0; }, } }'
run_case 9 'module sums;
enum Flag { Set(I32), Clear }
fn score(value: Result<Flag, Bool>) -> I32 {
    match value { Ok(flag) => {
        match flag { Flag.Set(x) => { return x; }, Flag.Clear => { return 0; }, }
    }, Err(_) => { return 0; }, }
}
fn main() -> I32 { return score(Ok(Flag.Set(9))); }'
run_case 0 'module sums;
fn main() -> I32 { let value: Option<I32> = None;
    match value { Some(x) => { panic("inactive Some payload"); },
                  None => { return 0; }, } }'
run_case 6 'module sums;
fn score(value: Result<I32, I32>) -> I32 {
    match value { Ok(x) => { return x; }, Err(e) => { return e; }, }
}
fn main() -> I32 { let value: Result<I32, I32> = if true { Ok(6) } else { Err(7) };
    return score(value); }'
run_case 13 'module sums;
fn score(value: Option<I32>) -> I32 {
    match value { Some(x) => { return x; }, _ => { return 0; }, }
}
fn main() -> I32 { return score(Some(13)); }'
run_case 0 'module sums;
fn score(value: Option<I32>) -> I32 {
    match value { Some(x) => { return x; }, None => { return 0; }, }
}
fn main() -> I32 { return score(None); }'
run_case 5 'module sums;
fn score(value: Result<I32, Bool>) -> I32 {
    match value { Ok(x) => { return x; }, Err(_) => { return 0; }, }
}
fn main() -> I32 { return score(Ok(5)); }'
run_case 12 'module sums;
fn score(value: Result<Option<I32>, Option<Bool>>) -> I32 {
    match value {
        Ok(inner) => { match inner {
            Some(x) => { return x; }, None => { return 0; }, } },
        Err(_) => { return 1; },
    }
}
fn main() -> I32 { let value: Result<Option<I32>, Option<Bool>> = Ok(Some(12));
    return score(value); }'

"$tmp/l001c" emit "$root/tests/fixtures/option_result/nested.l001" > "$tmp/nested.c"
rg -q 'typedef struct' "$tmp/nested.c"
rg -q 'l001_enum_inst_[0-9]+' "$tmp/nested.c"
rg -q 'l001_payload.l001_variant_Some.l001_slot_0' "$tmp/nested.c"
rg -q 'if \(l001_v_[0-9]+\.l001_tag != 0U\) l001_trap' "$tmp/nested.c"
! rg -q '\b(malloc|calloc|realloc|free)\(' "$tmp/nested.c"
l001_native_cc -std=c17 -O1 -fsanitize=undefined -fno-sanitize-recover=all "$tmp/nested.c" -o "$tmp/nested-ubsan"
status=0
"$tmp/nested-ubsan" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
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
        echo "expected Option/Result diagnostic: $fragment" >&2
        sed -n '1,6p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'L001-TYPE-AMBIGUOUS' 'fn main() -> I32 { let value = Some(1); return 0; }'
expect_error 'L001-TYPE-AMBIGUOUS' 'fn main() -> I32 { let value = None; return 0; }'
expect_error 'L001-TYPE-AMBIGUOUS' 'fn main() -> I32 { let value = Ok(1); return 0; }'
expect_error 'L001-TYPE-AMBIGUOUS' 'fn main() -> I32 { let value = Err(1); return 0; }'
expect_error 'L001-TYPE-AMBIGUOUS' 'fn main() -> I32 { Some(1); return 0; }'
expect_error 'Option requires 1 generic type argument' 'fn main() -> I32 {
    let value: Option<I32, Bool> = None; return 0; }'
expect_error 'Result requires 2 generic type arguments' 'fn main() -> I32 {
    let value: Result<I32> = Ok(1); return 0; }'
expect_error 'Result requires 2 generic type arguments' 'fn main() -> I32 {
    let value: Result<I32, Bool, I64> = Ok(1); return 0; }'
expect_error 'L001-UNSUPPORTED' 'fn main() -> I32 {
    let value: Option<Unknown> = None; return 0; }'
expect_error 'borrow type cannot be stored in a generic payload' 'fn main() -> I32 {
    let value: Option<&Text> = None; return 0; }'
expect_error 'borrow type cannot be stored in a generic payload' 'fn main() -> I32 {
    let value: Result<I32, Array<&Text>> = Ok(1); return 0; }'
expect_error "constructor 'Ok' is not a variant of Option<I32>" 'fn main() -> I32 {
    let value: Option<I32> = Ok(1); return 0; }'
expect_error "constructor 'Some' is not a variant of Result<I32,Bool>" 'fn main() -> I32 {
    let value: Result<I32, Bool> = Some(1); return 0; }'
expect_error 'variant payload arity mismatch' 'fn main() -> I32 {
    let value: Option<I32> = Some; return 0; }'
expect_error 'variant payload arity mismatch' 'fn main() -> I32 {
    let value: Option<I32> = Some(1, 2); return 0; }'
expect_error 'variant payload arity mismatch' 'fn main() -> I32 {
    let value: Option<I32> = None(); return 0; }'
expect_error 'variant payload arity mismatch' 'fn main() -> I32 {
    let value: Result<I32, Bool> = Err; return 0; }'
expect_error 'implicit conversion from Bool to I32' 'fn main() -> I32 {
    let value: Option<I32> = Some(true); return 0; }'
expect_error 'implicit conversion from Option<Bool> to Option<I32>' 'fn main() -> I32 {
    let first: Option<Bool> = Some(true);
    let second: Option<I32> = first; return 0; }'
expect_error 'implicit conversion from Result<Bool,I32> to Result<I32,Bool>' 'fn main() -> I32 {
    let first: Result<Bool, I32> = Ok(true);
    let second: Result<I32, Bool> = first; return 0; }'
expect_error 'integer literal cannot have type Bool' 'fn main() -> I32 {
    let value: Result<I32, Bool> = Err(1); return 0; }'
expect_error 'nonexhaustive enum match' 'fn main() -> I32 { let value: Option<I32> = Some(1);
    match value { Some(x) => { return x; }, } }'
expect_error "duplicate match arm 'Some'" 'fn main() -> I32 { let value: Option<I32> = Some(1);
    match value { Some(x) => { return x; }, Some(y) => { return y; },
                  None => { return 0; }, } }'
expect_error 'variant pattern payload arity mismatch' 'fn main() -> I32 { let value: Option<I32> = Some(1);
    match value { Some => { return 1; }, None => { return 0; }, } }'
expect_error "shadowing or duplicate local 'x'" 'fn main() -> I32 { let x: I32 = 1;
    let value: Option<I32> = Some(2);
    match value { Some(x) => { return x; }, None => { return 0; }, } }'

echo 'Option/Result Copy construction and matching checks passed'
echo "L001_CASES=$count"
