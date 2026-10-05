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
    local expected="$1" source="$2" profile executable status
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
                echo "record ($profile): expected $expected, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        else
            [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
                echo "record ($profile): expected $expected, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        fi
        count=$((count + 1))
    done
}

run_case 23 "$(<"$root/tests/fixtures/records/smoke.l001")"
run_case 63 'module records;
record Player { health: I64, armor: I64 }
fn damage(player: Player, amount: I64) -> Player {
    if amount < 0 { panic("negative damage"); }
    let next: I64 = if amount >= player.health { 0 } else { player.health - amount };
    return Player { health: next, armor: player.armor };
}
fn main() -> I32 { let p: Player = damage(Player { armor: 3, health: 10 }, 4);
    return std.num.to_i32_or_trap(p.health * 10 + p.armor); }'
run_case 34 'module records;
record Outer { child: Inner, extra: I32 }
record Inner { value: I32 }
fn main() -> I32 { let p: Outer = Outer { extra: 4, child: Inner { value: 3 } };
    let copy: Outer = p; return copy.child.value * 10 + copy.extra; }'
run_case 0 'module records;
record Empty { }
fn keep(value: Empty) -> Empty { return value; }
fn main() -> I32 { let value: Empty = keep(Empty { }); value; return 0; }'
run_case 13 'module records;
record Point { x: I32 }
fn main() -> I32 { var p: Point = Point { x: 1 }; let q: Point = p;
    p = Point { x: 3 }; return q.x * 10 + p.x; }'
run_case 8 'module records;
record Point { x: I32 }
fn main() -> I32 { let p = Point { x: 8 }; return p.x; }'
run_case 7 'module records;
record Point { x: I32 }
fn make() -> Point { return Point { x: 7 }; }
fn main() -> I32 { return make().x; }'
run_case 5 'module records;
record Point { x: I32 }
fn main() -> I32 { let p: Point = Point { x: 5 }; return (p).x; }'
run_case 5 'module records;
record Point { x: I32 }
fn main() -> I32 { let p: Point = if true { Point { x: 5 } } else { Point { x: 0 } };
    return p.x; }'
run_case 3 'module records;
record Point { x: I32 }
fn main() -> I32 { var p: Point = Point { x: 0 };
    for i in 0 .. 3 { p = Point { x: p.x + 1 }; }
    return p.x; }'
run_case 2 'module records;
record Sample { value: F32, enabled: Bool, nothing: Unit }
fn main() -> I32 { let p: Sample = Sample { nothing: (), enabled: true, value: 2.0 };
    if p.enabled { return std.num.to_i32_or_trap(p.value); } else { return 0; } }'
run_case 'trap:first field' 'module records;
record Pair { a: I32, b: I32 }
fn first() -> I32 { panic("first field"); }
fn second() -> I32 { panic("second field"); }
fn main() -> I32 { let p: Pair = Pair { b: first(), a: second() }; return p.a; }'
run_case 'trap:second field' 'module records;
record Pair { a: I32, b: I32 }
fn first() -> I32 { return 1; }
fn second() -> I32 { panic("second field"); }
fn main() -> I32 { let p: Pair = Pair { b: first(), a: second() }; return p.a; }'

printf '%s\n' 'module records;
record Pair { a: I32, b: I32 }
fn first() -> I32 { return 1; }
fn second() -> I32 { return 2; }
fn main() -> I32 { let p: Pair = Pair { b: first(), a: second() }; return p.b; }' > "$tmp/order.l001"
"$tmp/l001c" emit "$tmp/order.l001" > "$tmp/order.c"
mapfile -t calls < <(rg -n ' = l001_fn_(first|second)\(' "$tmp/order.c")
[[ "${#calls[@]}" -eq 2 && "${calls[0]}" == *l001_fn_first* &&
   "${calls[1]}" == *l001_fn_second* ]] || {
    echo 'record field expressions did not lower once in source order' >&2
    exit 1
}
mapfile -t assignments < <(rg -n 'l001_v_[0-9]+\.l001_field_(a|b) = l001_v_' "$tmp/order.c")
[[ "${#assignments[@]}" -eq 2 && "${assignments[0]}" == *.l001_field_b\ =* &&
   "${assignments[1]}" == *.l001_field_a\ =* ]] || {
    echo 'record fields were not assigned in source order' >&2
    exit 1
}
rg -q 'typedef struct \{' "$tmp/order.c"
! rg -q '\b(malloc|calloc|realloc|free)\(' "$tmp/order.c"
count=$((count + 1))

run_case 9 'module records;
record Keywords { int: I32, struct: I32 }
fn main() -> I32 { let p: Keywords = Keywords { struct: 4, int: 5 };
    return p.int + p.struct; }'

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/stderr" &&
        [[ "$(<"$tmp/stderr")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected record diagnostic: $fragment" >&2
        sed -n '1,6p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error "duplicate field 'x'" 'record Point { x: I32, x: I32 }
fn main() -> I32 { return 0; }'
expect_error "duplicate constructor field 'x'" 'record Point { x: I32, y: I32 }
fn main() -> I32 { let p: Point = Point { x: 1, x: 2, y: 3 }; return p.x; }'
expect_error "missing field 'y'" 'record Point { x: I32, y: I32 }
fn main() -> I32 { let p: Point = Point { x: 1 }; return p.x; }'
expect_error "unknown field 'z'" 'record Point { x: I32 }
fn main() -> I32 { let p: Point = Point { x: 1, z: 2 }; return p.x; }'
expect_error "unknown field 'z'" 'record Point { x: I32 }
fn main() -> I32 { let p: Point = Point { x: 1 }; return p.z; }'
expect_error 'field access requires a record value' 'fn main() -> I32 { let n: I32 = 1; return n.x; }'
expect_error "recursive inline record layout for 'Node'" 'record Node { next: Node }
fn main() -> I32 { return 0; }'
expect_error 'recursive inline record layout' 'record A { b: B }
record B { a: A }
fn main() -> I32 { return 0; }'
expect_error 'implicit conversion from B to A' 'record A { x: I32 }
record B { x: I32 }
fn accept(a: A) -> I32 { return a.x; }
fn main() -> I32 { let b: B = B { x: 1 }; return accept(b); }'
expect_error 'integer literal cannot have type Bool' 'record Flag { enabled: Bool }
fn main() -> I32 { let p: Flag = Flag { enabled: 1 }; return 0; }'
expect_error 'implicit conversion from Bool to I32' 'record Point { x: I32 }
fn main() -> I32 { let p: Point = Point { x: true }; return 0; }'
expect_error "duplicate or reserved record name 'Point'" 'record Point { x: I32 }
record Point { y: I32 }
fn main() -> I32 { return 0; }'
expect_error 'top-level constant requires scalar type' 'record Point { x: I32 }
const P: Point = Point { x: 1 };
fn main() -> I32 { return 0; }'
expect_error 'partial record moves are not supported' 'record Owned { text: Text }
fn main() -> I32 { let value: Owned = Owned { text: "owned" };
    let part: Text = move value.text; return 0; }'
run_case 2 'module records;
record Point { x: I32 }
fn main() -> I32 { var p: Point = Point { x: 1 }; p.x = 2; return p.x; }'

echo 'record layout, Copy, and field-order checks passed'
echo "L001_CASES=$count"
