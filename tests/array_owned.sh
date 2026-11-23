#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cc="${L001_TEST_CC:-gcc}"
count=0

bash "$root/tests/build_compiler.sh" "$tmp/l001c"

run_fixture() {
    local name="$1"
    local src="$root/tests/fixtures/array_owned/$name.l001"
    "$tmp/l001c" build "$src" -o "$tmp/$name-debug" --cc "$cc"
    "$tmp/$name-debug"
    count=$((count + 1))
    "$tmp/l001c" build "$src" --release -o "$tmp/$name-release" --cc "$cc"
    "$tmp/$name-release"
    count=$((count + 1))
}

run_fixture text_array
run_fixture drop_order
run_fixture nested_and_aggregates

# Verify reverse-order element drop and RHS-before-drop replacement trace.
"$tmp/l001c" emit "$root/tests/fixtures/array_owned/drop_order.l001" --kind c >"$tmp/drop_order.c"
"$cc" -std=c17 -O0 -DL001_TEST_DROP_TRACE "$tmp/drop_order.c" -o "$tmp/drop_order_trace"
"$tmp/drop_order_trace" >"$tmp/trace_out" 2>"$tmp/trace_err"
expected_trace=$'drop:two\ndrop:three\ndrop:TWO\ndrop:one'
actual_trace="$(cat "$tmp/trace_err")"
[[ "$actual_trace" == "$expected_trace" ]] || {
    echo "unexpected drop order trace:" >&2
    printf 'expected:\n%s\nactual:\n%s\n' "$expected_trace" "$actual_trace" >&2
    exit 1
}
count=$((count + 1))

# Verify MIR emission contains index_borrow for owned array element borrows.
"$tmp/l001c" emit "$root/tests/fixtures/array_owned/text_array.l001" --kind mir >"$tmp/text_array.mir"
rg -Fq 'index_borrow' "$tmp/text_array.mir" || {
    echo "expected index_borrow in MIR output" >&2
    exit 1
}
count=$((count + 1))

# Verify ASan/UBSan clean execution in debug and release when supported by host cc.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    for name in text_array drop_order nested_and_aggregates; do
        "$tmp/l001c" emit "$root/tests/fixtures/array_owned/$name.l001" --kind c >"$tmp/$name.c"
        "$cc" -std=c17 -O0 -g -fsanitize=address,undefined "$tmp/$name.c" -o "$tmp/$name-asan-o0"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$tmp/$name-asan-o0"
        count=$((count + 1))
        "$cc" -std=c17 -O2 -g -fsanitize=address,undefined "$tmp/$name.c" -o "$tmp/$name-asan-o2"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$tmp/$name-asan-o2"
        count=$((count + 1))
    done
fi

# Verify bounds traps (exit 101) on owned element borrow and replacement.
expect_trap() {
    local label="$1" source="$2" status=0
    printf 'module trap_case;\n%s\n' "$source" >"$tmp/$label.l001"
    "$tmp/l001c" build "$tmp/$label.l001" -o "$tmp/$label-exe" --cc "$cc"
    "$tmp/$label-exe" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 101 ]] || {
        echo "expected exit 101 trap for $label, got $status" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_trap oob_borrow 'fn main() -> I32 { let xs: Array<Text> = ["a"]; let _n: USize = std.text.byte_len(&xs[5]); return 0; }'
expect_trap oob_set 'fn main() -> I32 { var xs: Array<Text> = ["a"]; xs[5] = "b"; return 0; }'
expect_trap oob_mut_nested 'fn main() -> I32 { var grid: Array<Array<I64>> = [[1]]; std.array.push(&mut grid[3], 2); return 0; }'

# Verify compile-time diagnostics for illegal owned-array operations.
expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" >"$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "$cc" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" || {
        echo "expected diagnostic: $fragment" >&2
        sed -n '1,10p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'partial array moves are not supported' \
    'fn main() -> I32 { let xs: Array<Text> = ["a"]; let x: Text = xs[0]; return 0; }'
expect_error 'partial array moves are not supported' \
    'fn main() -> I32 { let xs: Array<Text> = ["a"]; let x: Text = move xs[0]; return 0; }'
expect_error 'overlapping borrow of root' \
    'fn main() -> I32 { var xs: Array<Text> = ["a"]; std.array.push(&mut xs, std.text.concat(&xs[0], &"!")); return 0; }'
expect_error 'borrow type cannot be stored in a generic payload' \
    'fn main() -> I32 { let xs: Array<&Text> = []; return 0; }'
expect_error 'std.array.sort supports only Array<I64> and Array<U64>' \
    'fn main() -> I32 { var xs: Array<Text> = ["b", "a"]; std.array.sort(&mut xs); return 0; }'
expect_error 'recursive inline record layout' \
    'record Node { children: Array<Node> } fn main() -> I32 { return 0; }'
expect_error 'mutable borrow requires an initialized mutable place' \
    'fn bad(xs: &Array<Array<I64>>) -> Unit { std.array.push(&mut xs[0], 1); return; } fn main() -> I32 { return 0; }'

echo 'Array<T> owned element runtime, drop-order, sanitizer, trap, and diagnostic checks passed'
echo "L001_CASES=$count"
