#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic "$root/tests/formatter_probe.cpp" \
    "$root/compiler/source.cpp" "$root/compiler/lexer.cpp" "$root/compiler/parser.cpp" \
    -o "$tmp/probe"
count=0

cp "$root/tests/fixtures/formatter/mixed.l001" "$tmp/mixed.l001"
cp "$tmp/mixed.l001" "$tmp/original.l001"
status=0
"$tmp/l001c" fmt "$tmp/mixed.l001" --check >"$tmp/check.out" 2>"$tmp/check.err" || status=$?
[[ "$status" -eq 1 ]]
cmp "$tmp/original.l001" "$tmp/mixed.l001"
rg -q 'would format' "$tmp/check.err"
count=$((count + 1))

"$tmp/l001c" fmt "$tmp/mixed.l001" >"$tmp/fmt.out"
"$tmp/probe" "$tmp/original.l001" "$tmp/mixed.l001"
"$tmp/l001c" check "$tmp/mixed.l001" >"$tmp/parse.out"
rg -q 'Option<I32>' "$tmp/mixed.l001"
count=$((count + 1))

cp "$tmp/mixed.l001" "$tmp/once.l001"
"$tmp/l001c" fmt "$tmp/mixed.l001" >"$tmp/again.out"
cmp "$tmp/once.l001" "$tmp/mixed.l001"
[[ ! -s "$tmp/again.out" ]]
"$tmp/l001c" fmt "$tmp/mixed.l001" --check
count=$((count + 1))

python3 - "$tmp/original.l001" "$tmp/crlf.l001" <<'PY'
import pathlib, sys
data = pathlib.Path(sys.argv[1]).read_bytes()
pathlib.Path(sys.argv[2]).write_bytes(data.replace(b'\n', b'\r\n'))
PY
cp "$tmp/crlf.l001" "$tmp/crlf-before.l001"
"$tmp/l001c" fmt "$tmp/crlf.l001" >"$tmp/crlf.out"
"$tmp/probe" "$tmp/crlf-before.l001" "$tmp/crlf.l001"
python3 - "$tmp/crlf.l001" <<'PY'
import pathlib, sys
data = pathlib.Path(sys.argv[1]).read_bytes()
assert b'\r' not in data
assert 'café'.encode() in data and 'Ω'.encode() in data
assert b'"Gr\xc3\xbc\xc3\x9fe\\n\\u{1F642}\\0"' in data
PY
"$tmp/l001c" fmt "$tmp/crlf.l001" --check
count=$((count + 1))

python3 - "$tmp/once.l001" "$tmp/edited.l001" <<'PY'
import pathlib, sys
data = pathlib.Path(sys.argv[1]).read_bytes()
assert data.count(b'return 1;') == 1
pathlib.Path(sys.argv[2]).write_bytes(data.replace(b'return 1;', b'return 10;'))
PY
"$tmp/l001c" fmt "$tmp/edited.l001" >"$tmp/edited.out"
python3 - "$tmp/once.l001" "$tmp/edited.l001" <<'PY'
import pathlib, sys
before, after = (pathlib.Path(p).read_bytes() for p in sys.argv[1:])
boundary = b'// Keep this comment with the second declaration.'
assert before.split(boundary, 1)[1] == after.split(boundary, 1)[1]
assert b'return 10;' in after
PY
"$tmp/l001c" fmt "$tmp/edited.l001" --check
count=$((count + 1))

cp "$root/tests/fixtures/m2_matrix/owned_paths.l001" "$tmp/aggregate.l001"
cp "$tmp/aggregate.l001" "$tmp/aggregate-before.l001"
"$tmp/l001c" fmt "$tmp/aggregate.l001" >"$tmp/aggregate.out"
"$tmp/probe" "$tmp/aggregate-before.l001" "$tmp/aggregate.l001"
"$tmp/l001c" check "$tmp/aggregate.l001" >"$tmp/aggregate-check.out"
"$tmp/l001c" fmt "$tmp/aggregate.l001" --check
count=$((count + 1))

printf 'module broken;\nfn main( -> I32 { return 0; }\n' >"$tmp/broken.l001"
cp "$tmp/broken.l001" "$tmp/broken-before.l001"
status=0
"$tmp/l001c" fmt "$tmp/broken.l001" >"$tmp/broken.out" 2>"$tmp/broken.err" || status=$?
[[ "$status" -eq 1 ]]
cmp "$tmp/broken-before.l001" "$tmp/broken.l001"
rg -q 'L001-SYN-' "$tmp/broken.err"
count=$((count + 1))

mkdir -p "$tmp/project/src"
printf '[project]\nname = "format_project"\nlanguage = "0.1"\nentry = "src/main.l001"\n' >"$tmp/project/l001.toml"
printf 'module app;\nfn main()->I32{return 0;}\n' >"$tmp/project/src/main.l001"
printf 'module helper;\nfn value()->I32{return 4;}\n' >"$tmp/project/src/helper.l001"
cp "$tmp/project/src/main.l001" "$tmp/project-main-before.l001"
status=0
"$tmp/l001c" fmt "$tmp/project" --check >"$tmp/project-check.out" 2>"$tmp/project-check.err" || status=$?
[[ "$status" -eq 1 ]]
cmp "$tmp/project-main-before.l001" "$tmp/project/src/main.l001"
"$tmp/l001c" fmt "$tmp/project" >"$tmp/project.out"
"$tmp/l001c" fmt "$tmp/project" --check
[[ "$(rg -c '^formatted ' "$tmp/project.out")" -eq 2 ]]
count=$((count + 1))

cp "$tmp/original.l001" "$tmp/json.l001"
status=0
"$tmp/l001c" fmt "$tmp/json.l001" --check --diagnostics json \
    >"$tmp/json.out" 2>"$tmp/json.err" || status=$?
[[ "$status" -eq 1 && ! -s "$tmp/json.err" ]]
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" "$tmp/json.out"
python3 - "$tmp/json.out" <<'PY'
import json, pathlib, sys
item = json.loads(pathlib.Path(sys.argv[1]).read_text())['diagnostics'][0]
assert item['code'] == 'L001-FMT-001' and item['category'] == 'source'
PY
count=$((count + 1))

echo "L001_CASES=$count"
