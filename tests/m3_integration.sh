#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
fixture="$root/tests/fixtures/m3_integration/project"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
count=0

"$tmp/l001c" check "$fixture" --dump-interfaces >"$tmp/interfaces"
[[ "$(wc -l <"$tmp/interfaces")" -eq 4 ]]
for module in app app.compute app.io app.native; do
    rg -q "^module $module interface=[0-9a-f]{16}$" "$tmp/interfaces"
done
count=$((count + 1))

python3 - "$root/schemas/capabilities-v1.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    caps = json.load(stream)
assert caps["verification"]["M3"] == "local_gcc_debug_release_integration_passed_parity_pending"
assert caps["verification"]["clang_lld_parity"] == "not_verified"
assert caps["verification"]["full_baseline"] == "not_implemented"
assert "windows_target" in caps["unsupported"]
assert "cross_package_dependency_source_linking" in caps["implemented"]
assert "cross_package_dependency_source_linking" not in caps["unsupported"]
assert "m3_integrated_required_std_modules_io_and_c_ffi" in caps["implemented"]
PY
count=$((count + 1))

for profile in debug release; do
    flags=()
    [[ "$profile" == release ]] && flags+=(--release)
    binary="$tmp/m3-$profile"
    "$tmp/l001c" build "$fixture" --cc "${L001_TEST_CC:-gcc}" -o "$binary" "${flags[@]}"
    [[ -x "$binary" && -f "$binary.c" && -f "$binary.units/l001_modules.h" ]]
    count=$((count + 1))
    [[ -f "$tmp/l001.lock" ]] && rg -q 'name = "seed"' "$tmp/l001.lock"
    count=$((count + 1))

    target="$tmp/data-$profile-é with space.bin"
    "$binary" "$target" >"$tmp/out" 2>"$tmp/err"
    [[ "$(<"$tmp/out")" == '42!' ]]
    count=$((count + 1)) # std.num formatting, native twice, and stdout contract
    [[ "$(<"$tmp/err")" == 'io-ok' ]]
    count=$((count + 1)) # std.console stderr contract
    printf '\303\251\0Z' >"$tmp/expected"
    cmp -s "$target" "$tmp/expected"
    count=$((count + 1)) # std.fs Text/bytes, std.text length/equality, std.array length

    status=0
    "$binary" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 10 && ! -s "$tmp/out" && ! -s "$tmp/err" ]]
    count=$((count + 1)) # std.process count and checked argument retrieval

    mkdir -p "$tmp/write-error-$profile"
    status=0
    "$binary" "$tmp/write-error-$profile" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 20 && "$(<"$tmp/out")" == '42!' && ! -s "$tmp/err" ]]
    count=$((count + 1)) # write error is Result.Err, not a trap

    python3 - "$binary.build.json" "$tmp/interfaces" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text(encoding="utf-8"))
assert len(data["source_hashes"]) == 4
assert list(data["dependency_hashes"]) == ["seed"]
assert len(data["dependency_hashes"]["seed"]) == 16
assert data["ffi_trust_boundaries"] == ["l001_integration_twice"]
assert "memory safety" in data["ffi_assumptions"]
assert "-lm" in data["flags"]
assert pathlib.Path(sys.argv[2]).read_text().count("interface=") == 4
PY
    count=$((count + 1)) # local manifest lock inputs and trust reporting
done

target="$tmp/driver-run-é with space.bin"
"$tmp/l001c" run "$fixture" --cc "${L001_TEST_CC:-gcc}" -o "$tmp/m3-driver" -- "$target" \
    >"$tmp/out" 2>"$tmp/err"
[[ "$(<"$tmp/out")" == '42!' && "$(<"$tmp/err")" == 'io-ok' ]]
cmp -s "$target" "$tmp/expected"
python3 - "$tmp/m3-driver.run.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    assert json.load(stream)["status"] == 0
PY
count=$((count + 1))

expect_source_error() {
    local name="$1" fragment="$2" status=0
    "$tmp/l001c" build "$tmp/$name" -o "$tmp/rejected-$name" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/rejected-$name" &&
       ! -e "$tmp/rejected-$name.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" &&
        rg -q ':[1-9][0-9]*:[1-9][0-9]*: error' "$tmp/err" || {
        echo "M3 source rejection failed: $name ($fragment)" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

cp -a "$fixture" "$tmp/missing-io"
sed -i 's/!{io, ffi}/!{ffi}/' "$tmp/missing-io/src/main.l001"
expect_source_error missing-io "must declare 'io'"

cp -a "$fixture" "$tmp/missing-ffi"
sed -i 's/!{io, ffi}/!{io}/' "$tmp/missing-ffi/src/main.l001"
expect_source_error missing-ffi "must declare 'ffi'"

cp -a "$fixture" "$tmp/hidden-ffi"
sed -i 's/-> I64 !{ffi} {/-> I64 {/' "$tmp/hidden-ffi/src/app/native.l001"
expect_source_error hidden-ffi "must declare 'ffi'"

cp -a "$fixture" "$tmp/unsafe-ffi"
sed -i 's/value: I64) -> I64 !{ffi};/value: Text) -> I64 !{ffi};/' \
    "$tmp/unsafe-ffi/src/app/native.l001"
expect_source_error unsafe-ffi 'L001-FFI-001'

cp -a "$fixture" "$tmp/missing-module"
sed -i 's/import app.compute;/import app.absent;/' "$tmp/missing-module/src/main.l001"
expect_source_error missing-module 'L001-MOD-001'

expect_config_error() {
    local name="$1" fragment="$2" status=0
    "$tmp/l001c" build "$tmp/$name" -o "$tmp/rejected-$name" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 2 && ! -e "$tmp/rejected-$name" &&
       ! -e "$tmp/rejected-$name.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" || {
        echo "M3 configuration rejection failed: $name ($fragment)" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

cp -a "$fixture" "$tmp/missing-dependency"
sed -i 's|deps/seed|deps/absent|' "$tmp/missing-dependency/l001.toml"
expect_config_error missing-dependency 'L001-CONFIG'

cp -a "$fixture" "$tmp/wrong-dependency"
sed -i 's/name = "seed"/name = "different"/' "$tmp/wrong-dependency/deps/seed/l001.toml"
expect_config_error wrong-dependency "dependency 'seed' declares project 'different'"

cp -a "$fixture" "$tmp/missing-native"
sed -i 's|native/twice.c|native/absent.c|' "$tmp/missing-native/l001.toml"
expect_config_error missing-native 'L001-CONFIG'

cp -a "$fixture" "$tmp/missing-symbol"
sed -i 's/l001_integration_twice/l001_unlinked_twice/' "$tmp/missing-symbol/native/twice.c"
status=0
"$tmp/l001c" build "$tmp/missing-symbol" -o "$tmp/rejected-symbol" --cc "${L001_TEST_CC:-gcc}" \
    >"$tmp/out" 2>"$tmp/err" || status=$?
[[ "$status" -eq 3 && ! -e "$tmp/rejected-symbol" &&
   -f "$tmp/rejected-symbol.c" && -f "$tmp/rejected-symbol.units/l001_modules.h" ]] &&
    rg -Fq 'l001_integration_twice' "$tmp/err"
count=$((count + 1))

echo 'M3 multi-module std, effects, manifest, I/O errors, and C bridge checks passed'
echo "L001_CASES=$count"
