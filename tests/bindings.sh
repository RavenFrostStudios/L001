#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

bash "$(dirname "$0")/build_compiler.sh" "$tmp/l001c"
count=0

run_positive() {
    local expected="$1" source="$2" profile executable status
    printf '%s\n' "$source" > "$tmp/probe.l001"
    for profile in debug release; do
        executable="$tmp/probe-$profile"
        local flags=()
        [[ "$profile" == release ]] && flags+=(--release)
        "$tmp/l001c" build "$tmp/probe.l001" -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        status=0
        "$executable" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        if [[ "$expected" == trap ]]; then
            [[ "$status" -eq 101 ]] && rg -q 'L001 runtime trap at source line [1-9]' "$tmp/stderr" || {
                echo "binding runtime ($profile): expected trap, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        else
            [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
                echo "binding runtime ($profile): expected $expected, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        fi
        count=$((count + 1))
    done
}

run_positive 8 "$(<"$root/tests/fixtures/bindings/assignment.l001")"
run_positive 6 'module probe;
fn main() -> I32 { var x: I32 = 1; x = x + 1; x = x * 3; return x; }'
run_positive 0 'module probe;
fn main() -> I32 {
    { let item: I32 = 1; item; }
    { let item: I32 = 2; item; }
    return 0;
}'
run_positive 7 'module probe;
fn main() -> I32 { { return 7; } }'
run_positive 0 'module probe;
fn reset() -> Unit { var x: I32 = 0; x = 1; return; }
fn main() -> I32 { reset(); return 0; }'
run_positive 5 'module probe;
fn bump(x: I32) -> I32 { var y: I32 = x; y = y + 1; return y; }
fn main() -> I32 { return bump(4); }'
run_positive 3 'module probe;
fn main() -> I32 { let n = 3; return std.num.to_i32_or_trap(n); }'
run_positive trap 'module probe;
fn fail() -> I32 { return 1 / 0; }
fn main() -> I32 { fail(); return 0; }'
run_positive 2 'module probe;
fn main() -> I32 { var x: I32 = 1; { x = 2; } return x; }'
run_positive 4 'module probe;
fn main() -> I32 { { let a: I32 = 1; a; } var a: I32 = 3; a = a + 1; return a; }'

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" check "$tmp/invalid.l001" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 ]] && rg -Fq "$fragment" "$tmp/stderr" &&
        [[ "$(<"$tmp/stderr")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected binding diagnostic: $fragment" >&2
        sed -n '1,5p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error "cannot assign to immutable 'x'" 'fn main() -> I32 { let x: I32 = 1; x = 2; return x; }'
expect_error "cannot assign to immutable 'x'" 'fn f(x: I32) -> I32 { x = 2; return x; }
fn main() -> I32 { return f(1); }'
expect_error "expected '='" 'fn main() -> I32 { let x: I32; return 0; }'
expect_error "expected '='" 'fn main() -> I32 { var x: I32; return 0; }'
expect_error "shadowing or duplicate local 'x'" 'fn main() -> I32 { let x: I32 = 1; { let x: I32 = 2; } return x; }'
expect_error "shadowing or duplicate local 'x'" 'fn f(x: I32) -> I32 { let x: I32 = 2; return x; }
fn main() -> I32 { return f(1); }'
expect_error "shadowing or duplicate local 'x'" 'fn main() -> I32 { let x: I32 = 1; let x: I32 = 2; return x; }'
expect_error "missing return in function 'main'" 'fn main() -> I32 { let x: I32 = 1; }'
expect_error "missing return in function 'f'" 'fn f() -> Unit { }
fn main() -> I32 { return 0; }'
expect_error 'unreachable statement after return' 'fn main() -> I32 { return 1; let x: I32 = 2; }'
expect_error 'unreachable statement after return' 'fn main() -> I32 { { return 1; } 2; }'
expect_error "unknown name 'local'" 'fn main() -> I32 { { let local: I32 = 1; } return local; }'
expect_error "unknown name 'x'" 'fn main() -> I32 { return x; let x: I32 = 1; }'
expect_error "unknown name 'x'" 'fn main() -> I32 { x = 1; return 0; }'
expect_error "unknown name 'x'" 'fn main() -> I32 { var x: I32 = x; return x; }'
expect_error "expected ';'" 'fn main() -> I32 { var x: I32 = 1; return x = 2; }'
expect_error 'literal exceeds I8' 'fn main() -> I32 { var x: I8 = 1; x = 256; return 0; }'
run_positive 2 'module probe;
fn main() -> I32 { while false { return 1; } return 2; }'

echo "binding, scope, and statement checks passed"
echo "L001_CASES=$count"
