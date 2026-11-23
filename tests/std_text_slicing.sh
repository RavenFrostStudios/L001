#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
if [[ ${L001_TEST_COMPILER+x} ]]; then
    compiler="$L001_TEST_COMPILER"
    [[ -f "$compiler" && -x "$compiler" ]] || {
        echo 'std_text_slicing: supplied test compiler is not an executable file' >&2
        exit 1
    }
else
    compiler="$tmp/l001c"
    bash "$root/tests/build_compiler.sh" "$compiler"
fi

count=0

# 1. Debug and release execution of ops and zero_alloc_on_err + allocation-trace verification
for profile in debug release; do
    flags=()
    optimize=-O0
    if [[ "$profile" == release ]]; then flags+=(--release); optimize=-O2; fi
    for fixture in ops zero_alloc_on_err cost_probe; do
        binary="$tmp/$fixture-$profile"
        "$compiler" build "$root/tests/fixtures/std_text_slicing/$fixture.l001" \
            -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        status=0
        "$binary" >"$tmp/out" 2>"$tmp/err" || status=$?
        [[ "$status" -eq 0 && ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
            echo "std_text_slicing $fixture ($profile): unexpected result $status" >&2
            sed -n '1,8p' "$tmp/err" >&2
            exit 1
        }
        count=$((count + 1))
    done

    # Zero-allocation trace check on invalid slices and empty to_bytes
    l001_native_cc -std=c17 "$optimize" -DL001_TEST_TEXT_ALLOC_TRACE -DL001_TEST_ARRAY_ALLOC_TRACE \
        "$tmp/zero_alloc_on_err-$profile.c" -o "$tmp/traced-$profile"
    "$tmp/traced-$profile" >"$tmp/out" 2>"$tmp/err"
    [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
        echo "std_text_slicing ($profile): unexpected allocation on invalid slice or empty to_bytes" >&2
        cat "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
done

# 2. Cost inspection check: byte_at/find_byte have zero allocations; to_bytes/slice_utf8 report allocations
python3 - "$compiler" "$root/tests/fixtures/std_text_slicing/cost_probe.l001" <<'PY'
import json, subprocess, sys
compiler, fixture = sys.argv[1], sys.argv[2]

def inspect_cost(symbol):
    proc = subprocess.run([compiler, "inspect", "cost", symbol, fixture, "--json"],
                          capture_output=True, text=True, check=True)
    return json.loads(proc.stdout)

pure_cost = inspect_cost("std_text_slicing_cost.inspect_only")["result"]
pure_allocs = [s for s in pure_cost["source_intent"]["sites"] if s["kind"] == "allocation"]
assert not pure_allocs, f"byte_at/find_byte should not allocate: {pure_allocs}"

alloc_cost = inspect_cost("std_text_slicing_cost.allocating_slice")["result"]
hir_allocs = {s["operation"] for s in alloc_cost["source_intent"]["sites"] if s["kind"] == "allocation"}
mir_allocs = {s["operation"] for s in alloc_cost["lowered_facts"]["sites"] if s["kind"] == "allocation"}
assert "std.text.to_bytes" in hir_allocs and "std.text.slice_utf8" in hir_allocs, hir_allocs
assert "text_to_bytes" in mir_allocs and "text_slice_utf8" in mir_allocs, mir_allocs
PY
count=$((count + 2))

# 3. Compile-time negative diagnostics
expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" >"$tmp/invalid.l001"
    "$compiler" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" &&
        [[ "$(<"$tmp/err")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected std_text_slicing diagnostic: $fragment" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'Text intrinsic argument count mismatch' \
    'fn main() -> I32 { let s: Text = "a"; let _b = std.text.byte_at(&s); return 0; }'
expect_error 'Text intrinsic argument count mismatch' \
    'fn main() -> I32 { let s: Text = "a"; let _p = std.text.find_byte(&s, 97); return 0; }'
expect_error 'Text intrinsic argument count mismatch' \
    'fn main() -> I32 { let s: Text = "a"; let _r = std.text.slice_utf8(&s, 0); return 0; }'
expect_error 'Text intrinsic argument count mismatch' \
    'fn main() -> I32 { let s: Text = "a"; let _b = std.text.to_bytes(&s, 0); return 0; }'
expect_error 'implicit conversion from Text to &Text' \
    'fn main() -> I32 { let s: Text = "a"; let _b = std.text.to_bytes(move s); return 0; }'
expect_error 'implicit conversion from I32 to USize' \
    'fn main() -> I32 { let s: Text = "a"; let i: I32 = 0; let _b = std.text.byte_at(&s, i); return 0; }'
expect_error 'implicit conversion from I32 to U8' \
    'fn main() -> I32 { let s: Text = "a"; let n: I32 = 97; let _p = std.text.find_byte(&s, n, 0); return 0; }'
expect_error 'indexing requires Array<T>' \
    'fn main() -> I32 { let s: Text = "a"; let _c = s[0]; return 0; }'

echo 'std.text byte_at, to_bytes, find_byte, and slice_utf8 checks passed'
echo "L001_CASES=$count"
