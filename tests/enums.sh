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
        if [[ "$expected" == trap:* ]]; then
            [[ "$status" -eq 101 ]] && rg -Fq "${expected#trap:}" "$tmp/stderr" || {
                echo "enum ($profile): expected $expected, got $status" >&2
                sed -n '1,6p' "$tmp/stderr" >&2
                exit 1
            }
        else
            [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
                echo "enum ($profile): expected $expected, got $status" >&2
                sed -n '1,6p' "$tmp/stderr" >&2
                exit 1
            }
        fi
        count=$((count + 1))
    done
}

run_case 23 "$(<"$root/tests/fixtures/enums/smoke.l001")"
run_case 43 'module enums;
enum Pair { Both(I32, I32), Empty }
fn score(value: Pair) -> I32 {
    match value {
        Pair.Both(left, right) => { return left * 10 + right; },
        Pair.Empty => { return 0; },
    }
}
fn main() -> I32 { return score(Pair.Both(4, 3)) + score(Pair.Empty); }'
run_case 8 'module enums;
enum Choice { A(I32), B }
fn main() -> I32 { let original: Choice = Choice.A(8); let copied: Choice = original;
    match copied { Choice.A(x) => { return x; }, Choice.B => { return 0; }, } }'
run_case 7 'module enums;
enum Choice { A(I32), B }
fn main() -> I32 { let value = Choice.A(7);
    match value { Choice.A(x) => { return x; }, Choice.B => { return 0; }, } }'
run_case 3 'module enums;
enum Choice { A(I32), B }
fn main() -> I32 { var value: Choice = Choice.B; value = Choice.A(3);
    match value { Choice.A(x) => { return x; }, Choice.B => { return 0; }, } }'
run_case 5 'module enums;
enum Choice { A(I32), B }
fn choose(flag: Bool) -> Choice { if flag { return Choice.A(5); } return Choice.B; }
fn main() -> I32 { match choose(true) {
    Choice.A(x) => { return x; }, Choice.B => { return 0; }, } }'
run_case 9 'module enums;
enum Choice { A(I32), B }
fn main() -> I32 { match Choice.A(9) { Choice.A(x) => { return x; }, _ => { return 0; }, } }'
run_case 0 'module enums;
enum Choice { A(I32), B }
fn main() -> I32 { match Choice.B { Choice.A(_) => { panic("inactive payload"); },
    Choice.B => { return 0; }, } }'
run_case 11 'module enums;
record Cell { value: I32 }
enum Choice { Present(Cell), Absent }
fn main() -> I32 { let c: Choice = Choice.Present(Cell { value: 11 });
    match c { Choice.Present(cell) => { return cell.value; },
              Choice.Absent => { return 0; }, } }'
run_case 12 'module enums;
enum Choice { Present(I32), Absent }
record Wrapper { choice: Choice }
fn main() -> I32 { let value: Wrapper = Wrapper { choice: Choice.Present(12) };
    match value.choice { Choice.Present(n) => { return n; },
                         Choice.Absent => { return 0; }, } }'
run_case 6 'module enums;
enum Choice { A(I32), B }
fn main() -> I32 { let value: Choice = if true { Choice.A(6) } else { Choice.B };
    match move value { Choice.A(x) => { return x; }, Choice.B => { return 0; }, } }'
run_case 4 'module enums;
enum Choice { A(I32), B }
fn main() -> I32 { var sum: I32 = 0; let value: Choice = Choice.A(4);
    match value { Choice.A(x) => { sum = x; }, Choice.B => { sum = 5; }, }
    return sum; }'
run_case 9 'module enums;
enum Choice { Small(I32), Wide(I64) }
fn main() -> I32 { let value: Choice = Choice.Wide(9);
    match value { Choice.Small(x) => { panic("inactive variant read"); },
                  Choice.Wide(y) => { return std.num.to_i32_or_trap(y); }, } }'
run_case 7 'module enums;
enum Inner { Value(I32) }
enum Outer { Wrapped(Inner), Empty }
fn main() -> I32 { let value: Outer = Outer.Wrapped(Inner.Value(7));
    match value {
        Outer.Wrapped(inner) => { match inner { Inner.Value(x) => { return x; }, } },
        Outer.Empty => { return 0; },
    } }'
run_case 'trap:first payload' 'module enums;
enum Pair { Both(I32, I32) }
fn first() -> I32 { panic("first payload"); }
fn second() -> I32 { panic("second payload"); }
fn main() -> I32 { let value: Pair = Pair.Both(first(), second());
    match value { Pair.Both(a, b) => { return a + b; }, } }'
run_case 'trap:second payload' 'module enums;
enum Pair { Both(I32, I32) }
fn first() -> I32 { return 1; }
fn second() -> I32 { panic("second payload"); }
fn main() -> I32 { let value: Pair = Pair.Both(first(), second());
    match value { Pair.Both(a, b) => { return a + b; }, } }'

"$tmp/l001c" emit "$root/tests/fixtures/enums/smoke.l001" > "$tmp/smoke.c"
rg -q 'uint32_t l001_tag;' "$tmp/smoke.c"
rg -q 'union \{' "$tmp/smoke.c"
rg -q 'l001_payload.l001_variant_Found.l001_slot_0' "$tmp/smoke.c"
rg -q 'if \(l001_v_[0-9]+\.l001_tag != 0U\) l001_trap' "$tmp/smoke.c"
! rg -q '\b(malloc|calloc|realloc|free)\(' "$tmp/smoke.c"
l001_native_cc -std=c17 -O1 -fsanitize=undefined -fno-sanitize-recover=all "$tmp/smoke.c" -o "$tmp/smoke-ubsan"
status=0
"$tmp/smoke-ubsan" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
[[ "$status" -eq 23 && ! -s "$tmp/stderr" ]]
count=$((count + 1))

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/stderr" &&
        [[ "$(<"$tmp/stderr")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected enum diagnostic: $fragment" >&2
        sed -n '1,6p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error "duplicate variant 'A'" 'enum Choice { A, A }
fn main() -> I32 { return 0; }'
expect_error "duplicate or reserved enum name 'Choice'" 'enum Choice { A }
enum Choice { B }
fn main() -> I32 { return 0; }'
expect_error "recursive inline enum layout" 'enum Loop { Next(Loop) }
fn main() -> I32 { return 0; }'
expect_error "recursive inline record layout" 'record Node { next: Loop }
enum Loop { Next(Node) }
fn main() -> I32 { return 0; }'
expect_error "unknown variant 'Choice.C'" 'enum Choice { A, B }
fn main() -> I32 { let value: Choice = Choice.C; return 0; }'
expect_error 'variant payload arity mismatch' 'enum Choice { A(I32), B }
fn main() -> I32 { let value: Choice = Choice.A; return 0; }'
expect_error 'variant payload arity mismatch' 'enum Choice { A(I32), B }
fn main() -> I32 { let value: Choice = Choice.A(1, 2); return 0; }'
expect_error 'variant payload arity mismatch' 'enum Choice { A, B }
fn main() -> I32 { let value: Choice = Choice.A(1); return 0; }'
expect_error 'implicit conversion from Bool to I32' 'enum Choice { A(I32) }
fn main() -> I32 { let value: Choice = Choice.A(true); return 0; }'
expect_error 'implicit conversion from Other to Choice' 'enum Choice { A }
enum Other { A }
fn main() -> I32 { let value: Choice = Other.A; return 0; }'
expect_error 'nonexhaustive enum match' 'enum Choice { A, B }
fn main() -> I32 { match Choice.A { Choice.A => { return 1; }, } }'
expect_error "duplicate match arm 'Choice.A'" 'enum Choice { A, B }
fn main() -> I32 { match Choice.A { Choice.A => { return 1; },
    Choice.A => { return 2; }, Choice.B => { return 0; }, } }'
expect_error 'unreachable enum match arm' 'enum Choice { A, B }
fn main() -> I32 { match Choice.A { _ => { return 1; }, Choice.B => { return 0; }, } }'
expect_error 'unreachable enum match arm' 'enum Choice { A, B }
fn main() -> I32 { match Choice.A { Choice.A => { return 1; },
    Choice.B => { return 0; }, _ => { return 2; }, } }'
expect_error 'variant pattern payload arity mismatch' 'enum Choice { A(I32), B }
fn main() -> I32 { match Choice.A(1) { Choice.A => { return 1; },
    Choice.B => { return 0; }, } }'
expect_error 'variant pattern payload arity mismatch' 'enum Choice { A(I32), B }
fn main() -> I32 { match Choice.A(1) { Choice.A(x, y) => { return 1; },
    Choice.B => { return 0; }, } }'
expect_error "unknown variant 'Choice.C'" 'enum Choice { A, B }
fn main() -> I32 { match Choice.A { Choice.C => { return 1; },
    Choice.B => { return 0; }, } }'
expect_error 'enum match requires qualified variant of Choice' 'enum Choice { A, B }
enum Other { A }
fn main() -> I32 { match Choice.A { Other.A => { return 1; },
    Choice.B => { return 0; }, } }'
expect_error "shadowing or duplicate local 'x'" 'enum Choice { A(I32) }
fn main() -> I32 { let x: I32 = 1;
    match Choice.A(2) { Choice.A(x) => { return x; }, } }'
expect_error "requires consuming 'match move'" 'enum Owned { Textual(Text) }
fn main() -> I32 { let value: Owned = Owned.Textual("x");
    match value { Owned.Textual(_) => { return 0; }, } }'

echo 'enum construction, matching, and layout checks passed'
echo "L001_CASES=$count"
