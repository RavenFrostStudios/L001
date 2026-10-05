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
            echo "borrow ($profile): expected $expected, got $status" >&2
            sed -n '1,8p' "$tmp/stderr" >&2
            exit 1
        }
        count=$((count + 1))
    done
}

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/stderr" &&
        [[ "$(<"$tmp/stderr")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected borrow diagnostic: $fragment" >&2
        sed -n '1,8p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

run_case 12 "$(<"$root/tests/fixtures/borrows/smoke.l001")"
run_case 8 'module borrows;
fn sum(a: &I32, b: &I32) -> I32 { return a + b; }
fn main() -> I32 { let value: I32 = 4; return sum(&value, &value); }'
run_case 7 'module borrows;
fn read(value: &I32) -> I32 { return value; }
fn main() -> I32 { return read(&7); }'
run_case 9 'module borrows;
record Box { count: I32 }
fn read(value: &Box) -> I32 { return value.count; }
fn main() -> I32 { let box: Box = Box { count: 9 }; return read(&box); }'
run_case 6 'module borrows;
fn bump(value: &mut I32) -> Unit { value = value + 1; return; }
fn main() -> I32 { var value: I32 = 4; bump(&mut value); bump(&mut value); return value; }'
run_case 6 'module borrows;
record Box { count: I32, other: I32 }
fn bump(value: &mut I32) -> Unit { value = value + 1; return; }
fn advance(value: &mut Box) -> Unit { value.count = value.count + 1; return; }
fn main() -> I32 { var value: Box = Box { count: 4, other: 9 };
    advance(&mut value); bump(&mut value.count); return value.count; }'
run_case 5 'module borrows;
fn borrowed(value: &Text) -> I32 { return 5; }
fn main() -> I32 { let value: Text = "hello";
    let answer: I32 = borrowed(&value); let moved: Text = move value; return answer; }'
run_case 5 'module borrows;
fn bump(value: &mut I32) -> Unit { value = value + 1; return; }
fn relay(value: &mut I32) -> Unit { bump(&mut value); bump(value); return; }
fn main() -> I32 { var value: I32 = 3; relay(&mut value); return value; }'
run_case 3 'module borrows;
fn make() -> I32 { return 3; }
fn read(value: &I32) -> I32 { return value; }
fn main() -> I32 { return read(&make()); }'
run_case 1 'module borrows;
record Owned { text: Text, count: I32 }
fn read(value: &Owned) -> I32 { return value.count; }
fn main() -> I32 { let value: Owned = Owned { text: "a", count: 1 };
    return read(&value); }'

expect_error "overlapping borrow of root 'value'" 'fn both(a: &mut I32, b: &mut I32) -> I32 { return 0; }
fn main() -> I32 { var value: I32 = 1; return both(&mut value, &mut value); }'
expect_error "overlapping borrow of root 'value'" 'fn both(a: &I32, b: I32) -> I32 { return 0; }
fn bump(value: &mut I32) -> I32 { value = value + 1; return 0; }
fn main() -> I32 { var value: I32 = 1; return both(&value, bump(&mut value)); }'
expect_error "overlapping borrow of root 'value'" 'record Pair { left: I32, right: I32 }
fn both(a: &mut I32, b: &mut I32) -> I32 { return 0; }
fn main() -> I32 { var value: Pair = Pair { left: 1, right: 2 };
    return both(&mut value.left, &mut value.right); }'
expect_error "overlapping borrow of root 'value'" 'fn outer(a: &I32, b: I32) -> I32 { return 0; }
fn inner(a: I32, b: &mut I32) -> I32 { return 0; }
fn main() -> I32 { var value: I32 = 1;
    return outer(&value, inner(0, &mut value)); }'
expect_error "move overlaps active borrow of root 'value'" 'fn both(a: &Text, b: Text) -> I32 { return 0; }
fn main() -> I32 { let value: Text = "x"; return both(&value, move value); }'
expect_error "mutable borrow requires an initialized mutable place" 'fn bump(value: &mut I32) -> I32 { return 0; }
fn main() -> I32 { return bump(&mut 1); }'
expect_error "mutable borrow requires an initialized mutable place" 'fn bump(value: &mut I32) -> I32 { return 0; }
fn main() -> I32 { let value: I32 = 1; return bump(&mut value); }'
expect_error "mutable borrow requires an initialized mutable place" 'record Box { value: I32 }
fn take(value: &mut I32) -> I32 { return 0; }
fn make() -> Box { return Box { value: 1 }; }
fn main() -> I32 { return take(&mut make().value); }'
expect_error "borrow is only allowed as a call argument" 'fn main() -> I32 { let value: I32 = 1; let borrowed = &value; return 0; }'
expect_error "borrow cannot escape through a return type" 'fn escape(value: &I32) -> &I32 { return value; }
fn main() -> I32 { return 0; }'
expect_error "borrow type cannot be stored in a record" 'record Bad { value: &I32 }
fn main() -> I32 { return 0; }'
expect_error "borrow type cannot be stored in a local" 'fn main() -> I32 { let value: I32 = 1; let borrowed: &I32 = &value; return 0; }'
expect_error "borrow type cannot be stored in a generic payload" 'fn main() -> I32 {
    let value: Option<&I32> = None; return 0; }'
run_case 0 "$(<"$root/tests/fixtures/cleanup/borrow_replace.l001")"
expect_error "borrow argument must use '&' or a borrowed parameter" 'fn read(value: &I32) -> I32 { return value; }
fn main() -> I32 { return read(1); }'

echo "L001_CASES=$count"
