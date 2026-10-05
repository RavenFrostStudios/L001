#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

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
            echo "match/constant ($profile): expected $expected, got $status" >&2
            sed -n '1,5p' "$tmp/stderr" >&2
            exit 1
        }
        count=$((count + 1))
    done
}

run_case 1 'module matchtest;
fn main() -> I32 { match true { true => { return 1; }, false => { return 2; }, } }'
run_case 2 'module matchtest;
fn main() -> I32 { match false { true => { return 1; }, false => { return 2; } } }'
run_case 3 'module matchtest;
fn main() -> I32 { match false { true => { return 1; }, _ => { return 3; } } }'
run_case 4 'module matchtest;
fn main() -> I32 { let n: I32 = 4; match n { 4 => { return 4; }, _ => { return 0; } } }'
run_case 5 'module matchtest;
fn main() -> I32 { let n: I8 = -2; match n { -2 => { return 5; }, _ => { return 0; } } }'
run_case 6 'module matchtest;
fn main() -> I32 { let n: U8 = 9; match n { 1 => { return 1; }, 9 => { return 6; }, _ => { return 0; } } }'
run_case 7 'module matchtest;
fn main() -> I32 { var n: I32 = 1; match false { true => { n = 9; }, false => { n = 7; } } return n; }'
run_case 7 'module matchtest;
fn main() -> I32 { match 1 { 1 => { let local: I32 = 7; return local; }, _ => { return 0; } } }'
run_case 4 'module matchtest;
fn main() -> I32 { var n: I32 = 0;
    for i in 0 .. 5 { match i { 2 => { continue; }, 4 => { break; }, _ => { n = n + std.num.to_i32_or_trap(i); } } }
    return n; }'
run_case 42 'module matchtest;
const BASE: I32 = 6 * 7;
fn main() -> I32 { return BASE; }'
run_case 12 'module matchtest;
const A: I32 = 4;
const B: I32 = A * 3;
fn main() -> I32 { return B; }'
run_case 8 'module matchtest;
const FIRST: I32 = SECOND * 2;
const SECOND: I32 = 4;
fn main() -> I32 { return FIRST; }'
run_case 1 'module matchtest;
const MIN: I8 = -128;
fn main() -> I32 { match MIN { -128 => { return 1; }, _ => { return 0; } } }'
run_case 15 'module matchtest;
const MASK: U8 = (1 << 4) - 1;
fn main() -> I32 { return std.num.to_i32_or_trap(MASK); }'
run_case 2 'module matchtest;
const FLAG: Bool = 2 < 3 && !false;
fn main() -> I32 { match FLAG { true => { return 2; }, false => { return 0; } } }'
run_case 1 'module matchtest;
const SAFE: Bool = false && (1 / 0 == 0);
fn main() -> I32 { match SAFE { false => { return 1; }, true => { return 0; } } }'
run_case 4 'module matchtest;
const FRACTION: F32 = 1.5 + 0.5;
fn main() -> I32 { return std.num.to_i32_or_trap(FRACTION * 2.0); }'
run_case 3 'module matchtest;
const FRACTION: F64 = 1.25 + 1.75;
fn main() -> I32 { return std.num.to_i32_or_trap(FRACTION); }'
run_case 0 'module matchtest;
pub const NOTHING: Unit = ();
fn main() -> I32 { NOTHING; return 0; }'
run_case 3 'module matchtest;
const END: I64 = 3;
fn main() -> I32 { var n: I32 = 0; for i in 0 .. END { n = n + 1; } return n; }'
run_case 1 'module matchtest;
const MAXIMUM: U64 = 18446744073709551615;
fn main() -> I32 { match MAXIMUM { 18446744073709551615 => { return 1; }, _ => { return 0; } } }'

printf '%s\n' 'module matchtest;
fn select() -> I32 { return 2; }
fn main() -> I32 { match select() { 2 => { return 1; }, _ => { return 0; } } }' > "$tmp/order.l001"
"$tmp/l001c" emit "$tmp/order.l001" > "$tmp/order.c"
[[ "$(rg -c ' = l001_fn_select\(' "$tmp/order.c")" -eq 1 ]] || {
    echo 'match subject was not materialized exactly once' >&2
    exit 1
}
count=$((count + 1))

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 ]] && rg -Fq "$fragment" "$tmp/stderr" &&
        [[ "$(<"$tmp/stderr")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] &&
        [[ ! -e "$tmp/invalid-exe.c" && ! -e "$tmp/invalid-exe" ]] || {
        echo "expected pre-emission diagnostic: $fragment" >&2
        sed -n '1,5p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'nonexhaustive Bool match' 'fn main() -> I32 { match true { true => { return 1; } } }'
expect_error 'integer match requires wildcard arm' 'fn main() -> I32 { match 1 { 1 => { return 1; } } }'
expect_error "duplicate match arm '1'" 'fn main() -> I32 { match 1 { 1 => { return 1; }, 0x1 => { return 2; }, _ => { return 0; } } }'
expect_error "duplicate match arm 'true'" 'fn main() -> I32 { match true { true => { return 1; }, true => { return 2; }, _ => { return 0; } } }'
expect_error 'unreachable match arm after wildcard' 'fn main() -> I32 { match 1 { _ => { return 1; }, 2 => { return 2; } } }'
expect_error 'unreachable match arm after exhaustive Bool patterns' 'fn main() -> I32 { match true { true => { return 1; }, false => { return 0; }, _ => { return 2; } } }'
expect_error 'match pattern exceeds I8' 'fn main() -> I32 { let n: I8 = 0; match n { 128 => { return 1; }, _ => { return 0; } } }'
expect_error 'Bool match requires true, false' 'fn main() -> I32 { match true { 1 => { return 1; }, _ => { return 0; } } }'
expect_error 'scalar match requires Bool or integer subject' 'fn main() -> I32 { match 1.0 { _ => { return 0; } } }'
expect_error 'trapping constant expression' 'const BAD: I32 = 1 / 0; fn main() -> I32 { return 0; }'
expect_error 'constant expression out of range for I8' 'const BAD: I8 = 100 + 100; fn main() -> I32 { return 0; }'
expect_error 'trapping constant expression' 'const BAD: U8 = 0 - 1; fn main() -> I32 { return 0; }'
expect_error 'constant expression out of range for F64' 'const BAD: F64 = 1.0 / 0.0; fn main() -> I32 { return 0; }'
expect_error 'constant expressions cannot call functions' 'fn f() -> I32 { return 1; } const BAD: I32 = f(); fn main() -> I32 { return 0; }'
expect_error 'unsupported constant expression' 'const BAD: I32 = if true { 1 } else { 2 }; fn main() -> I32 { return 0; }'
expect_error 'literal exceeds U8' 'const BAD: U8 = 256; fn main() -> I32 { return 0; }'
expect_error 'cyclic constant dependency' 'const FIRST: I32 = SECOND; const SECOND: I32 = FIRST; fn main() -> I32 { return 0; }'
expect_error "cannot assign to immutable constant 'VALUE'" 'const VALUE: I32 = 1; fn main() -> I32 { VALUE = 2; return 0; }'
expect_error "shadowing or duplicate local 'VALUE'" 'const VALUE: I32 = 1; fn main() -> I32 { let VALUE: I32 = 2; return 0; }'
expect_error "duplicate match arm '0'" 'fn main() -> I32 { match 0 { -0 => { return 1; }, 0 => { return 2; }, _ => { return 0; } } }'

echo 'scalar match and restricted constant checks passed'
echo "L001_CASES=$count"
