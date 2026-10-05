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
    local expected="$1" source="$2" profile executable status message
    printf '%s\n' "$source" > "$tmp/probe.l001"
    for profile in debug release; do
        executable="$tmp/probe-$profile"
        local flags=()
        [[ "$profile" == release ]] && flags+=(--release)
        "$tmp/l001c" build "$tmp/probe.l001" -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        status=0
        "$executable" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        if [[ "$expected" == trap:* ]]; then
            message="${expected#trap:}"
            [[ "$status" -eq 101 ]] &&
                rg -q "^L001 runtime trap at source line [1-9][0-9]*: ${message}$" "$tmp/stderr" || {
                echo "conditional ($profile): expected panic '$message', got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        else
            [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
                echo "conditional ($profile): expected $expected, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        fi
        count=$((count + 1))
    done
}

run_case 7 "$(<"$root/tests/fixtures/conditional/smoke.l001")"
run_case 'trap:scalar' 'module conditional;
record Pair { value: I64 }
fn scalar_panic() -> I32 { panic("scalar"); }
fn owned_panic() -> Text { panic("owned"); }
fn record_panic() -> Pair { panic("record"); }
fn main() -> I32 { return scalar_panic(); }'
for profile in debug release; do
    optimize=-O0
    [[ "$profile" == release ]] && optimize=-O2
    l001_native_cc -std=c17 "$optimize" -Werror=return-type \
        "$tmp/probe-$profile.c" -o "$tmp/noreturn-$profile"
    status=0
    "$tmp/noreturn-$profile" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 101 && ! -s "$tmp/stdout" &&
       "$(<"$tmp/stderr")" == 'L001 runtime trap at source line 3: scalar' ]]
    count=$((count + 1))
done
run_case 4 'module conditional;
fn bad() -> Bool { panic("rhs ran"); }
fn main() -> I32 { if true || bad() { return 4; } else { return 0; } }'
run_case 'trap:rhs ran' 'module conditional;
fn bad() -> Bool { panic("rhs ran"); }
fn main() -> I32 { if true && bad() { return 1; } else { return 0; } }'
run_case 'trap:rhs ran' 'module conditional;
fn bad() -> Bool { panic("rhs ran"); }
fn main() -> I32 { if false || bad() { return 1; } else { return 0; } }'
run_case 3 'module conditional;
fn main() -> I32 { let x: I32 = if true { 3 } else { 1 / 0 }; return x; }'
run_case 5 'module conditional;
fn main() -> I32 { let x: I32 = if false { 1 / 0 } else { 5 }; return x; }'
run_case 4 'module conditional;
fn main() -> I32 { if true { return 4; } else { panic("skipped"); } }'
run_case 2 'module conditional;
fn main() -> I32 { let x: I32 = 2; if x == 1 { return 1; }
    else if x == 2 { return 2; } else { return 3; } }'
run_case 2 'module conditional;
fn main() -> I32 { if false { return 1; } return 2; }'
run_case 5 'module conditional;
fn main() -> I32 { var x: I32 = 1; if true { x = 5; } return x; }'
run_case 6 'module conditional;
fn main() -> I32 { var x: I32 = 1; if false { x = 5; } else { x = 6; } return x; }'
run_case 4 'module conditional;
fn choose(flag: Bool) -> Bool { return if flag { true } else { false }; }
fn main() -> I32 { if choose(true) { return 4; } else { return 5; } }'
run_case 1 'module conditional;
fn main() -> I32 { if !false && true { return 1; } else { return 0; } }'
run_case 9 'module conditional;
fn main() -> I32 { if 2 < 3 && 4 >= 4 && true == !false { return 9; } else { return 0; } }'
run_case 3 'module conditional;
fn main() -> I32 { if false || (true && true) { return 3; } else { return 0; } }'
run_case 'trap:explicit panic' 'module conditional;
fn main() -> I32 { panic("explicit panic"); }'
run_case 12 'module conditional;
fn first() -> I32 { return 1; }
fn second() -> I32 { return 2; }
fn pair(a: I32, b: I32) -> I32 { return a * 10 + b; }
fn main() -> I32 { return pair(first(), second()); }'
run_case 'trap:first argument' 'module conditional;
fn first() -> I32 { panic("first argument"); }
fn second() -> I32 { panic("second argument"); }
fn pair(a: I32, b: I32) -> I32 { return a + b; }
fn main() -> I32 { return pair(first(), second()); }'
run_case 'trap:second argument' 'module conditional;
fn first() -> I32 { panic("first argument"); }
fn second() -> I32 { panic("second argument"); }
fn pair(a: I32, b: I32) -> I32 { return a + b; }
fn main() -> I32 { return pair(second(), first()); }'
run_case 'trap:second argument' 'module conditional;
fn first() -> I32 { return 1; }
fn second() -> I32 { panic("second argument"); }
fn pair(a: I32, b: I32) -> I32 { return a + b; }
fn main() -> I32 { return pair(first(), second()); }'

printf '%s\n' 'module order;
fn first() -> I32 { return 1; }
fn second() -> I32 { return 2; }
fn pair(a: I32, b: I32) -> I32 { return a + b; }
fn main() -> I32 { return pair(first(), second()); }' > "$tmp/order.l001"
"$tmp/l001c" emit "$tmp/order.l001" > "$tmp/order.c"
mapfile -t calls < <(rg -n ' = l001_fn_(first|second)\(' "$tmp/order.c")
[[ "${#calls[@]}" -eq 2 && "${calls[0]}" == *l001_fn_first* &&
   "${calls[1]}" == *l001_fn_second* ]] || {
    echo 'call arguments were not materialized once in source order' >&2
    exit 1
}
count=$((count + 1))

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" check "$tmp/invalid.l001" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 ]] && rg -Fq "$fragment" "$tmp/stderr" &&
        [[ "$(<"$tmp/stderr")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected conditional diagnostic: $fragment" >&2
        sed -n '1,5p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'integer literal cannot have type Bool' 'fn main() -> I32 { if 1 { return 1; } else { return 0; } }'
expect_error 'implicit conversion from I32 to Bool' 'fn main() -> I32 { let condition: I32 = 1; if condition { return 1; } else { return 0; } }'
expect_error 'integer literal cannot have type Bool' 'fn main() -> I32 { let x: I32 = if 1 { 2 } else { 3 }; return x; }'
expect_error 'integer literal cannot have type Bool' 'fn main() -> I32 { if true && 1 { return 1; } else { return 0; } }'
expect_error 'integer literal cannot have type Bool' 'fn main() -> I32 { if !1 { return 1; } else { return 0; } }'
expect_error 'implicit conversion from Bool to I32' 'fn main() -> I32 { return if true { 1 } else { false }; }'
expect_error 'panic requires one quoted Text message' 'fn main() -> I32 { panic(); }'
expect_error 'panic requires one quoted Text message' 'fn main() -> I32 { panic(1); }'
expect_error "missing return in function 'main'" 'fn main() -> I32 { if true { return 1; } }'
expect_error 'unreachable statement after return' 'fn main() -> I32 { if true { return 1; } else { return 2; } return 3; }'
expect_error 'unreachable statement after return' 'fn main() -> I32 { panic("stop"); return 1; }'
expect_error "unknown name 'hidden'" 'fn main() -> I32 { if true { let hidden: I32 = 1; } return hidden; }'
run_case 0 'module conditional;
fn main() -> I32 { "text"; return 0; }'

echo "conditional, order, and panic checks passed"
echo "L001_CASES=$count"
