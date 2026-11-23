#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
count=0

check_json() {
    python3 "$root/tests/validate_diagnostics.py" \
        "$root/schemas/diagnostics-v1.json" "$1"
    count=$((count + 1))
}

expect_json() {
    local name="$1" expected_status="$2" category="$3" code="$4"
    shift 4
    local status=0
    "$tmp/l001c" "$@" --diagnostics json >"$tmp/$name.json" 2>"$tmp/$name.log" || status=$?
    [[ "$status" -eq "$expected_status" ]] || {
        echo "unexpected JSON diagnostic status for $name: $status" >&2
        sed -n '1,8p' "$tmp/$name.log" >&2
        exit 1
    }
    check_json "$tmp/$name.json"
    python3 - "$tmp/$name.json" "$expected_status" "$category" "$code" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    data = json.load(stream)
assert data["status"] == int(sys.argv[2])
assert data["diagnostics"] and data["diagnostics"][0]["category"] == sys.argv[3]
assert data["diagnostics"][0]["code"] == sys.argv[4]
PY
    count=$((count + 1))
}

expect_json syntax 1 source L001-SYN-002 check "$root/examples/m0_invalid.l001"
python3 - "$tmp/syntax.json" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
span = data["diagnostics"][0]["span"]
source = pathlib.Path(data["diagnostics"][0]["file"]).read_bytes()
assert (span["start"], span["end"]) == (47, 48)
assert source[span["start"]:span["end"]] == b";"
assert (span["line"], span["column"], span["end_column"]) == (4, 16, 17)
PY
count=$((count + 1))

expect_json type 1 source L001-TYPE-AMBIGUOUS check "$root/tests/fixtures/scalar/ambiguous_none.l001"
expect_json effect 1 source L001-EFFECT-002 check "$root/tests/fixtures/effects/missing_direct.l001"
printf 'module invalid;\nextern "C" fn bad(value: Text) -> I64 !{ffi};\nfn main() -> I32 { return 0; }\n' >"$tmp/ffi.l001"
expect_json ffi 1 source L001-FFI-001 check "$tmp/ffi.l001"
expect_json module 1 source L001-MOD-001 check "$root/tests/fixtures/modules/missing/src/main.l001"
expect_json linked-effect 1 source L001-EFFECT-002 check \
    "$root/tests/fixtures/effects/multi_missing/src/main.l001"
python3 - "$tmp/linked-effect.json" <<'PY'
import json, pathlib, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    item = json.load(stream)["diagnostics"][0]
span = item["span"]
source = pathlib.Path(item["file"]).read_bytes()
assert source[span["start"]:span["end"]] == b"app.work.value()"
PY
count=$((count + 1))

printf 'module invalid;\nfn main() -> I32 { return 0; }\n\377' >"$tmp/invalid-utf8.l001"
expect_json utf8 1 source L001-LEX-001 check "$tmp/invalid-utf8.l001"
python3 - "$tmp/utf8.json" "$tmp/invalid-utf8.l001" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
source = pathlib.Path(sys.argv[2]).read_bytes()
span = data["diagnostics"][0]["span"]
assert span["end"] == span["start"] + 1 == len(source)
assert source[span["start"]:span["end"]] == b"\xff"
PY
count=$((count + 1))

status=0
"$tmp/l001c" check "$root/examples/m0_reserved.l001" --diagnostics json \
    >"$tmp/multiple.json" 2>"$tmp/multiple.log" || status=$?
[[ "$status" -eq 1 && ! -s "$tmp/multiple.log" ]]
check_json "$tmp/multiple.json"
python3 - "$tmp/multiple.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    data = json.load(stream)
assert len(data["diagnostics"]) == 2
assert all(item["category"] == "source" and item["span"] for item in data["diagnostics"])
PY
count=$((count + 1))

expect_json config 2 configuration L001-CONFIG-001 check "$tmp/missing.l001"
expect_json cli 2 configuration L001-CLI-001 check "$root/examples/m0_exit.l001" --unknown
expect_json tool 3 toolchain L001-TOOL-001 build "$root/examples/m0_exit.l001" \
    -o "$tmp/no-compiler" --cc "$tmp/not-a-compiler"
[[ -f "$tmp/no-compiler.c" && ! -e "$tmp/no-compiler" ]]
python3 - "$tmp/tool.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    diagnostic = json.load(stream)["diagnostics"][0]
assert "generated C:" in diagnostic["related"][0]["message"]
assert diagnostic["span"] is None and diagnostic["file"] is None
PY
count=$((count + 1))

printf '#!/bin/sh\nif [ "$1" = --version ]; then echo fake-cc-1; exit 0; fi\necho native compile failed >&2\nexit 1\n' >"$tmp/failing-cc"
chmod +x "$tmp/failing-cc"
expect_json backend 3 toolchain L001-TOOL-002 build "$root/examples/m0_exit.l001" \
    -o "$tmp/backend-failure" --cc "$tmp/failing-cc"
[[ -f "$tmp/backend-failure.c" && ! -e "$tmp/backend-failure" ]]
rg -q 'native compile failed' "$tmp/backend.log"
count=$((count + 1))

"$tmp/l001c" check "$root/examples/m0_exit.l001" --diagnostics json \
    --dump-hir >"$tmp/success.json" 2>"$tmp/success.log"
check_json "$tmp/success.json"
rg -q '^module .* file=' "$tmp/success.log"
python3 - "$tmp/success.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    assert json.load(stream)["diagnostics"] == []
PY
count=$((count + 1))

"$tmp/l001c" emit "$root/examples/m0_exit.l001" --diagnostics json \
    >"$tmp/emit.json" 2>"$tmp/emit.log"
check_json "$tmp/emit.json"
python3 - "$tmp/emit.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    data = json.load(stream)
assert data["status"] == 0 and data["diagnostics"] == []
assert "Generated by l001c MIR" in data["generated_c"]
PY
count=$((count + 1))

"$tmp/l001c" doctor --cc "${L001_TEST_CC:-gcc}" --diagnostics json >"$tmp/doctor.json" 2>"$tmp/doctor.log"
check_json "$tmp/doctor.json"
rg -q '^host: Linux x86-64' "$tmp/doctor.log"
count=$((count + 1))

"$tmp/l001c" doctor "$root/tests/fixtures/m3_integration/project" --cc "${L001_TEST_CC:-gcc}" \
    --diagnostics json >"$tmp/doctor-project.json" 2>"$tmp/doctor-project.log"
check_json "$tmp/doctor-project.json"
rg -q '^project: m3_integration$' "$tmp/doctor-project.log"
count=$((count + 1))

target="$tmp/run-é with space.bin"
"$tmp/l001c" run "$root/tests/fixtures/m3_integration/project" --cc "${L001_TEST_CC:-gcc}" \
    -o "$tmp/json-run" --diagnostics json -- "$target" \
    >"$tmp/run.json" 2>"$tmp/run.log"
check_json "$tmp/run.json"
[[ ! -s "$tmp/run.log" ]]
python3 - "$tmp/run.json" <<'PY'
import base64, json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    data = json.load(stream)
assert data["status"] == 0 and data["diagnostics"] == []
streams = data["program_streams"]
assert base64.b64decode(streams["stdout_base64"]) == b"42!\n"
assert base64.b64decode(streams["stderr_base64"]) == b"io-ok\n"
assert not streams["stdout_truncated"] and not streams["stderr_truncated"]
PY
count=$((count + 1))

status=0
"$tmp/l001c" run "$root/tests/fixtures/m3_integration/project" --cc "${L001_TEST_CC:-gcc}" \
    -o "$tmp/json-run" --diagnostics json \
    >"$tmp/runtime.json" 2>"$tmp/runtime.log" || status=$?
[[ "$status" -eq 10 ]]
check_json "$tmp/runtime.json"
python3 - "$tmp/runtime.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    data = json.load(stream)
assert data["status"] == 10
assert data["diagnostics"][0]["category"] == "runtime"
assert data["diagnostics"][0]["code"] == "L001-RUN-001"
assert data["program_streams"]["stdout_base64"] == ""
PY
count=$((count + 1))

"$tmp/l001c" check "$root/examples/m0_invalid.l001" --diagnostics text \
    >"$tmp/text.out" 2>"$tmp/text.err" && exit 1
[[ ! -s "$tmp/text.out" ]]
rg -q 'm0_invalid.l001"?:4:16: error' "$tmp/text.err"
count=$((count + 1))

c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -DL001_TEST_INJECT_INTERNAL \
    "$root/compiler/main.cpp" "$root/compiler/checker.cpp" "$root/compiler/source.cpp" "$root/compiler/lexer.cpp" \
    "$root/compiler/parser.cpp" "$root/compiler/formatter.cpp" "$root/compiler/semantic.cpp" "$root/compiler/scalar.cpp" \
    "$root/compiler/mir.cpp" "$root/compiler/mir_lower.cpp" "$root/compiler/mir_verify.cpp" "$root/compiler/manifest.cpp" "$root/compiler/metadata.cpp" \
    "$root/compiler/inspect.cpp" "$root/compiler/edit.cpp" "$root/compiler/invalidation.cpp" -o "$tmp/internal-l001c"
status=0
"$tmp/internal-l001c" __test_internal --diagnostics json \
    >"$tmp/internal.json" 2>"$tmp/internal.log" || status=$?
[[ "$status" -eq 4 && ! -s "$tmp/internal.log" ]]
check_json "$tmp/internal.json"
python3 - "$tmp/internal.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    data = json.load(stream)
assert data["status"] == 4
assert data["diagnostics"][0]["category"] == "internal"
assert data["diagnostics"][0]["code"] == "L001-INTERNAL-001"
PY
count=$((count + 1))

echo 'versioned JSON diagnostics, byte spans, categories, and stream isolation passed'
echo "L001_CASES=$count"
