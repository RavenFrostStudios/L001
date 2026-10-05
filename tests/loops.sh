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
        if [[ "$expected" == trap:* ]]; then
            [[ "$status" -eq 101 ]] &&
                rg -Fq "${expected#trap:}" "$tmp/stderr" || {
                    echo "loop ($profile): expected $expected, got $status" >&2
                    sed -n '1,5p' "$tmp/stderr" >&2
                    exit 1
                }
        else
            [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
                echo "loop ($profile): expected $expected, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        fi
        count=$((count + 1))
    done
}

run_case 3 'module loop;
fn main() -> I32 { var i: I32 = 0; while i < 3 { i = i + 1; } return i; }'
run_case 0 'module loop;
fn main() -> I32 { var i: I32 = 0; while false { i = 9; } return i; }'
run_case 4 'module loop;
fn main() -> I32 { var i: I32 = 0; var sum: I32 = 0;
    while i < 5 { i = i + 1; if i == 2 { continue; } if i == 4 { break; } sum = sum + i; }
    return sum; }'
run_case 6 'module loop;
fn main() -> I32 { var outer: I32 = 0; var count: I32 = 0;
    while outer < 3 { outer = outer + 1; var inner: I32 = 0;
        while inner < 4 { inner = inner + 1; if inner == 3 { break; } count = count + 1; }
    } return count; }'
run_case 10 'module loop;
fn main() -> I32 { var sum: I32 = 0; for i in 0 .. 5 { sum = sum + std.num.to_i32_or_trap(i); } return sum; }'
run_case 0 'module loop;
fn main() -> I32 { var count: I32 = 0; for i in 3 .. 3 { count = count + 1; } return count; }'
run_case 0 'module loop;
fn main() -> I32 { var count: I32 = 0; for i in 5 .. 3 { count = count + 1; } return count; }'
run_case 1 'module loop;
fn main() -> I32 { let first: U8 = 254; var count: I32 = 0;
    for i in first .. 255 { count = count + 1; } return count; }'
run_case 0 'module loop;
fn main() -> I32 { let first: U8 = 255; var count: I32 = 0;
    for i in first .. 255 { count = count + 1; } return count; }'
run_case 2 'module loop;
fn main() -> I32 { let first: I8 = -128; var count: I32 = 0;
    for i in first .. -126 { count = count + 1; } return count; }'
run_case 1 'module loop;
fn main() -> I32 { let first: U64 = 18446744073709551614;
    let last: U64 = 18446744073709551615; var count: I32 = 0;
    for i in first .. last { count = count + 1; } return count; }'
run_case 4 'module loop;
fn main() -> I32 { var sum: I32 = 0;
    for i in 0 .. 5 { if i == 2 { continue; } if i == 4 { break; }
        sum = sum + std.num.to_i32_or_trap(i); } return sum; }'
run_case 6 'module loop;
fn main() -> I32 { var count: I32 = 0;
    for i in 0 .. 3 { for j in 0 .. 4 { if j == 2 { break; } count = count + 1; } }
    return count; }'
run_case 3 'module loop;
fn main() -> I32 { var sum: I32 = 0;
    for i in 0 .. 3 { for j in 0 .. 2 { if j == 0 { continue; }
        sum = sum + std.num.to_i32_or_trap(i); } }
    return sum; }'
run_case 6 'module loop;
fn start() -> I64 { return 1; }
fn end() -> I64 { return 4; }
fn main() -> I32 { var sum: I32 = 0;
    for i in start() .. end() { sum = sum + std.num.to_i32_or_trap(i); }
    return sum; }'
run_case 'trap:start endpoint' 'module loop;
fn start() -> I64 { panic("start endpoint"); }
fn end() -> I64 { panic("end endpoint"); }
fn main() -> I32 { for i in start() .. end() { } return 0; }'
run_case 'trap:end endpoint' 'module loop;
fn start() -> I64 { return 5; }
fn end() -> I64 { panic("end endpoint"); }
fn main() -> I32 { for i in start() .. end() { } return 0; }'

printf '%s\n' 'module order;
fn start() -> I64 { return 0; }
fn end() -> I64 { return 2; }
fn main() -> I32 { for i in start() .. end() { } return 0; }' > "$tmp/order.l001"
"$tmp/l001c" emit "$tmp/order.l001" > "$tmp/order.c"
mapfile -t calls < <(rg -n ' = l001_fn_(start|end)\(' "$tmp/order.c")
[[ "${#calls[@]}" -eq 2 && "${calls[0]}" == *l001_fn_start* &&
   "${calls[1]}" == *l001_fn_end* ]] || {
    echo 'range endpoints were not materialized once in source order' >&2
    exit 1
}
count=$((count + 1))

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" check "$tmp/invalid.l001" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 ]] && rg -Fq "$fragment" "$tmp/stderr" &&
        [[ "$(<"$tmp/stderr")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected loop diagnostic: $fragment" >&2
        sed -n '1,5p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'break outside loop' 'fn main() -> I32 { break; return 0; }'
expect_error 'continue outside loop' 'fn main() -> I32 { continue; return 0; }'
expect_error 'break outside loop' 'fn main() -> I32 { if true { break; } return 0; }'
expect_error 'integer literal cannot have type Bool' 'fn main() -> I32 { while 1 { break; } return 0; }'
expect_error "cannot assign to immutable 'i'" 'fn main() -> I32 { for i in 0 .. 2 { i = 1; } return 0; }'
expect_error "unknown name 'i'" 'fn main() -> I32 { for i in 0 .. 2 { } return std.num.to_i32_or_trap(i); }'
expect_error "shadowing or duplicate local 'i'" 'fn main() -> I32 { let i: I64 = 1; for i in 0 .. 2 { } return 0; }'
expect_error "shadowing or duplicate local 'i'" 'fn main() -> I32 { for i in 0 .. 2 { for i in 0 .. 2 { } } return 0; }'
expect_error 'for range endpoints must have integer type' 'fn main() -> I32 { for i in true .. false { } return 0; }'
expect_error 'implicit conversion from I32 to I64' 'fn main() -> I32 { let a: I64 = 1; let b: I32 = 2; for i in a .. b { } return 0; }'
expect_error "missing return in function 'main'" 'fn main() -> I32 { while true { return 1; } }'
expect_error "missing return in function 'main'" 'fn main() -> I32 { for i in 0 .. 1 { return 1; } }'
expect_error 'unreachable statement after return or loop control' 'fn main() -> I32 { while true { break; return 1; } return 0; }'
expect_error 'unreachable statement after return or loop control' 'fn main() -> I32 { for i in 0 .. 1 { continue; i; } return 0; }'

echo "loop and range checks passed"
echo "L001_CASES=$count"
