#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
project="$root/tests/fixtures/c_ffi/project"
count=0

"$tmp/l001c" check "$project" --dump-hir >"$tmp/hir"
rg -q 'extern function @.*l001_native_twice.*ffi_trust_boundary=1' "$tmp/hir"
rg -q 'call @.*ffi_trust_boundary=1' "$tmp/hir"
count=$((count + 1))
for profile in debug release; do
    flags=()
    [[ "$profile" == release ]] && flags+=(--release)
    "$tmp/l001c" build "$project" --cc "${L001_TEST_CC:-gcc}" -o "$tmp/ffi-$profile" "${flags[@]}"
    "$tmp/ffi-$profile"
    rg -q 'extern.*l001_native_twice|int64_t l001_native_twice' "$tmp/ffi-$profile.units/l001_modules.h"
    rg -q 'void l001_native_touch' "$tmp/ffi-$profile.units/l001_modules.h"
    python3 - "$tmp/ffi-$profile.build.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    data = json.load(stream)
assert data["ffi_trust_boundaries"] == ["l001_native_twice", "l001_native_swap", "l001_native_touch"]
assert "memory safety" in data["ffi_assumptions"]
assert "native wrapper.c" in " ".join(data["flags"])
assert "native include" in " ".join(data["flags"])
assert "-lm" in data["flags"]
PY
    count=$((count + 1))
done

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\nfn main() -> I32 { return 0; }\n' "$source" >"$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" &&
        rg -q ':[1-9][0-9]*:[1-9][0-9]*: error' "$tmp/err" || {
        echo "extern C rejection failed: $fragment" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'L001-FFI-001' 'extern "C" fn bad(value: Text) -> I64 !{ffi};'
expect_error 'L001-FFI-001' 'extern "C" fn bad(value: Array<I64>) -> I64 !{ffi};'
expect_error 'L001-FFI-001' 'extern "C" fn bad(value: &I64) -> I64 !{ffi};'
expect_error 'L001-FFI-001' 'extern "C" fn bad(value: &mut I64) -> I64 !{ffi};'
expect_error 'L001-FFI-001' 'record Bad { value: Text } extern "C" fn bad(value: Bad) -> I64 !{ffi};'
expect_error 'L001-FFI-001' 'extern "C" fn bad(value: Unit) -> I64 !{ffi};'
expect_error 'L001-FFI-001' 'enum Choice { A, B } extern "C" fn bad(value: Choice) -> I64 !{ffi};'
expect_error 'L001-FFI-001' 'extern "C" fn bad() -> Text !{ffi};'
expect_error 'L001-FFI-001' 'extern "C" fn bad(value: Result<I64,I64>) -> I64 !{ffi};'
expect_error 'L001-FFI-001' 'extern "C" fn inline(value: I64) -> I64 !{ffi};'
expect_error 'L001-FFI-001' 'extern "C" fn l001_fn_probe(value: I64) -> I64 !{ffi};'
expect_error 'L001-EFFECT-002' 'extern "C" fn bad(value: I64) -> I64;'
expect_error 'L001-SYN-' 'extern "C" fn bad(value: I64, ...) -> I64 !{ffi};'
expect_error 'L001-SYN-' 'extern "C" fn bad(callback: fn(I64) -> I64) -> I64 !{ffi};'

printf 'module invalid;\nextern "C" fn native(value: I64) -> I64 !{ffi};\nfn main() -> I32 { let x: I64 = native(2); return 0; }\n' >"$tmp/missing-effect.l001"
status=0
"$tmp/l001c" build "$tmp/missing-effect.l001" -o "$tmp/missing-effect" --cc "${L001_TEST_CC:-gcc}" \
    >"$tmp/out" 2>"$tmp/err" || status=$?
[[ "$status" -eq 1 && ! -e "$tmp/missing-effect.c" ]] &&
    rg -Fq "must declare 'ffi'" "$tmp/err"
count=$((count + 1))

mkdir -p "$tmp/argv-project/src"
printf 'module main;\nfn main() -> I32 { return 0; }\n' >"$tmp/argv-project/src/main.l001"
printf '[project]\nname="argv_probe"\nlanguage="0.1"\nentry="src/main.l001"\n[native]\nsources=["$(touch PWNED).c"]\n' >"$tmp/argv-project/l001.toml"
status=0
"$tmp/l001c" build "$tmp/argv-project" -o "$tmp/argv-probe" --cc "${L001_TEST_CC:-gcc}" \
    >"$tmp/out" 2>"$tmp/err" || status=$?
[[ "$status" -ne 0 && ! -e "$tmp/argv-project/PWNED" && ! -e "$tmp/PWNED" &&
   ! -e "$tmp/argv-probe" ]] && rg -q 'native|missing' "$tmp/err"
count=$((count + 1))

echo 'extern C scalar/record bridge, effect propagation, and unsafe-boundary rejections passed'
echo "L001_CASES=$count"
