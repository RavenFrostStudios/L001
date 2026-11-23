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

for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$root/tests/fixtures/map_runtime/ops.l001" \
        -o "$tmp/ops-$profile" --cc "$cc" "${flags[@]}"
    "$tmp/ops-$profile"
    count=$((count + 1))
done

# ASan/UBSan leak and UB verification at -O0 and -O2.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/map_runtime/ops.l001" --kind c >"$tmp/ops.c"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/ops.c" -lm -o "$tmp/ops-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$tmp/ops-asan$opt"
        count=$((count + 1))
    done
fi

# Verify CST trivia-preserving formatter round-trips Map<K, V> syntax.
"$tmp/l001c" fmt "$root/tests/fixtures/map_runtime/ops.l001" --check
count=$((count + 1))

# Verify layout inspection reports Map<Text,I64> kind and size.
"$tmp/l001c" inspect layout "Map<Text,I64>" "$root/tests/fixtures/map_runtime/ops.l001" --json >"$tmp/layout.json"
python3 - "$tmp/layout.json" <<'PY'
import json, sys
data = json.load(open(sys.argv[1], encoding="utf-8"))
res = data["result"]
assert res["kind"] == "map", data
assert res["size"] == 56, data
assert res["alignment"] == 8, data
assert res["ownership"] == "owned", data
assert len(res["fields"]) == 7, data
PY
count=$((count + 1))

# Negative diagnostics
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

expect_error 'Map key type must be Text, Bool, or integer' \
    'fn main() -> I32 { var m: Map<F64, I32> = std.map.new(); return 0; }'
expect_error 'borrow type cannot be stored in a generic payload' \
    'fn main() -> I32 { var m: Map<&Text, I32> = std.map.new(); return 0; }'
expect_error 'borrow type cannot be stored in a generic payload' \
    'fn main() -> I32 { var m: Map<Text, &Text> = std.map.new(); return 0; }'
expect_error 'L001-TYPE-AMBIGUOUS: std.map.new requires Map<K,V> context' \
    'fn main() -> I32 { let m = std.map.new(); return 0; }'
expect_error 'is not cloneable' \
    'fn bad(m: &Map<Text, File>) -> I32 { let _o = std.map.get(m, &"a"); return 0; } fn main() -> I32 { return 0; }'
expect_error 'is not cloneable' \
    'fn bad(m: &Map<Text, Tensor>) -> I32 { let _c = std.map.clone(m); return 0; } fn main() -> I32 { return 0; }'
expect_error 'L001-FFI-001' \
    'extern "C" fn bad(m: Map<Text, I64>) -> I32 !{ffi}; fn main() -> I32 { return 0; }'
expect_error "overlapping borrow of root 'm'" \
    'fn main() -> I32 { var m: Map<Text, I64> = std.map.new(); let _x = std.map.insert(&mut m, "a", std.num.to_i64_or_trap(std.map.len(&m))); return 0; }'
expect_error 'implicit conversion from Text to &Text is not allowed' \
    'fn main() -> I32 { var m: Map<Text, I64> = std.map.new(); let _x = std.map.get(&m, "a"); return 0; }'

echo 'Map<K, V> runtime, insertion order, rehash, nested/handle cleanup, sanitizer, and diagnostic checks passed'
echo "L001_CASES=$count"
