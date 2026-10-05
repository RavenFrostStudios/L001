#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
cp -R "$root/tests/fixtures/metadata/project" "$tmp/project"
count=0

"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/base.json"
python3 -m json.tool "$root/schemas/symbol-metadata-v1.json" >/dev/null
python3 - "$tmp/base.json" <<'PY'
import json, pathlib, re, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert data['schema_version'] == 1
assert {'app', 'app.lib'} == {m['module'] for m in data['module_interfaces']}
functions = {f['qualified_name']: f for f in data['functions']}
types = {t['qualified_name']: t for t in data['types']}
assert {'app.main', 'app.lib.twice'} <= functions.keys()
assert {'app.lib.Pair', 'app.lib.Choice'} <= types.keys(), types.keys()
twice = functions['app.lib.twice']
assert twice['public'] and twice['parameters'] == [
    {'name': 'value', 'type': 'I32', 'ownership': 'copy'}]
assert twice['return_type'] == 'I32' and twice['ownership'] == 'copy'
assert twice['referenced_types'] == ['I32']
assert types['app.lib.Pair']['ownership'] == 'copy'
assert types['app.lib.Choice']['ownership'] == 'copy'
assert types['app.lib.Pair']['body_hash'] is None
assert any(c['qualified_name'] == 'app.lib.twice' and
           c['symbol_id'] == twice['symbol_id'] for c in functions['app.main']['callees'])
for item in data['functions'] + data['types']:
    assert item['status'] == {'check': 'passed', 'test': 'not_run', 'proof': 'not_requested'}
    assert item['cost']['transitive'] == item['trap']['transitive'] == 'unknown'
    assert item['specifications'] == {'preconditions': [], 'postconditions': [], 'invariants': []}
    assert all(re.fullmatch(r'[0-9a-f]{16}', item[key]) for key in
               ['symbol_id', 'file_id', 'document_hash', 'source_hash', 'interface_hash'])
    source = pathlib.Path(item['source_file']).read_bytes()
    span = item['source_span']
    assert 0 <= span['start'] < span['end'] <= len(source)
    assert source[span['start']:span['end']]
PY
count=$((count + 1))

python3 - "$tmp/project/src/app/lib.l001" <<'PY'
import pathlib, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text()
assert text.count('return value + value;') == 1
path.write_text(text.replace('return value + value;', 'return value * 2;'))
PY
"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/body.json"
python3 - "$tmp/base.json" "$tmp/body.json" <<'PY'
import json, pathlib, sys
old, new = (json.loads(pathlib.Path(p).read_text()) for p in sys.argv[1:])
def find(data, name): return next(x for x in data['functions'] if x['qualified_name'] == name)
a, b = find(old, 'app.lib.twice'), find(new, 'app.lib.twice')
assert a['symbol_id'] == b['symbol_id']
assert a['interface_hash'] == b['interface_hash']
assert a['body_hash'] != b['body_hash']
assert a['source_hash'] != b['source_hash']
assert a['document_hash'] != b['document_hash']
assert next(m for m in old['module_interfaces'] if m['module'] == 'app.lib') == \
       next(m for m in new['module_interfaces'] if m['module'] == 'app.lib')
assert a['status'] == b['status']
PY
count=$((count + 1))

python3 - "$tmp/project/src/app/lib.l001" <<'PY'
import pathlib, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text()
assert text.count('pub fn twice(value: I32) -> I32') == 1
path.write_text(text.replace('pub fn twice(value: I32) -> I32',
                             'pub fn twice( value : I32 ) -> I32'))
PY
"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/spacing.json"
"$tmp/l001c" fmt "$tmp/project/src/app/lib.l001" >"$tmp/fmt.out"
"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/formatted.json"
python3 - "$tmp/spacing.json" "$tmp/formatted.json" <<'PY'
import json, pathlib, sys
old, new = (json.loads(pathlib.Path(p).read_text()) for p in sys.argv[1:])
def find(data, name): return next(x for x in data['functions'] if x['qualified_name'] == name)
a, b = find(old, 'app.lib.twice'), find(new, 'app.lib.twice')
assert a['symbol_id'] == b['symbol_id']
assert a['interface_hash'] == b['interface_hash']
assert a['body_hash'] == b['body_hash']
assert a['document_hash'] != b['document_hash']
assert a['source_hash'] != b['source_hash']
PY
count=$((count + 1))

python3 - "$tmp/project/src/app/lib.l001" <<'PY'
import pathlib, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text()
assert text.count('fn twice(value: I32) -> I32') == 1
path.write_text(text.replace('fn twice(value: I32) -> I32', 'fn twice(value: I64) -> I64'))
PY
"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/signature.json"
python3 - "$tmp/body.json" "$tmp/signature.json" <<'PY'
import json, pathlib, sys
old, new = (json.loads(pathlib.Path(p).read_text()) for p in sys.argv[1:])
def find(data, name): return next(x for x in data['functions'] if x['qualified_name'] == name)
a, b = find(old, 'app.lib.twice'), find(new, 'app.lib.twice')
assert a['symbol_id'] == b['symbol_id']
assert a['interface_hash'] != b['interface_hash']
assert b['parameters'][0] == {'name': 'value', 'type': 'I64', 'ownership': 'copy'}
assert b['return_type'] == 'I64'
assert next(m for m in old['module_interfaces'] if m['module'] == 'app.lib') != \
       next(m for m in new['module_interfaces'] if m['module'] == 'app.lib')
assert b['status']['proof'] == 'not_requested'
PY
count=$((count + 1))

python3 - "$tmp/project/src/app/lib.l001" <<'PY'
import pathlib, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text()
assert text.count('left: I32') == 1
path.write_text(text.replace('left: I32', 'left: I64'))
PY
"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/type.json"
python3 - "$tmp/signature.json" "$tmp/type.json" <<'PY'
import json, pathlib, sys
old, new = (json.loads(pathlib.Path(p).read_text()) for p in sys.argv[1:])
def find(data): return next(x for x in data['types'] if x['qualified_name'] == 'app.lib.Pair')
a, b = find(old), find(new)
assert a['symbol_id'] == b['symbol_id']
assert a['interface_hash'] != b['interface_hash']
assert b['referenced_types'] == ['I32', 'I64']
assert b['status']['proof'] == 'not_requested'
PY
count=$((count + 1))

"$tmp/l001c" build "$tmp/project" --cc "${L001_TEST_CC:-gcc}" >"$tmp/build.out"
"$tmp/project/build/debug/metadata" >"$tmp/run.out"
"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/after-run.json"
python3 - "$tmp/after-run.json" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert all(item['status'] == {'check': 'passed', 'test': 'not_run', 'proof': 'not_requested'}
           for item in data['functions'] + data['types'])
PY
count=$((count + 1))

"$tmp/l001c" check "$tmp/project" --dump-metadata --diagnostics json \
    >"$tmp/envelope.json" 2>"$tmp/envelope.err"
[[ ! -s "$tmp/envelope.err" ]]
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" "$tmp/envelope.json"
python3 - "$tmp/envelope.json" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert data['status'] == 0 and data['diagnostics'] == []
assert data['symbol_metadata']['schema_version'] == 1
PY
count=$((count + 1))

printf 'module invalid;\nfn main( -> I32 { return 0; }\n' >"$tmp/invalid.l001"
status=0
"$tmp/l001c" check "$tmp/invalid.l001" --dump-metadata \
    >"$tmp/invalid.out" 2>"$tmp/invalid.err" || status=$?
[[ "$status" -eq 1 && ! -s "$tmp/invalid.out" ]]
rg -q 'L001-SYN-' "$tmp/invalid.err"
count=$((count + 1))

python3 "$root/tests/validate_diagnostics.py" "$root/schemas/symbol-metadata-v1.json" \
    "$tmp/base.json" "$tmp/body.json" "$tmp/spacing.json" "$tmp/formatted.json" \
    "$tmp/signature.json" "$tmp/type.json" "$tmp/after-run.json"
count=$((count + 1))

"$tmp/l001c" check "$root/tests/fixtures/m3_integration/project" --dump-metadata \
    >"$tmp/effects.json"
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/symbol-metadata-v1.json" \
    "$tmp/effects.json"
python3 - "$tmp/effects.json" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
functions = {f['qualified_name']: f for f in data['functions']}
main = functions['app.main']
assert main['declared_effects'] == main['inferred_effects'] == ['ffi', 'io']
assert any(c['qualified_name'] == 'app.compute.render' and c['symbol_id']
           for c in main['callees'])
assert functions['app.compute.render']['cost']['local_allocates'] is True
assert functions['app.compute.render']['trap']['local_possible'] is True
assert all(f['status']['proof'] == 'not_requested' for f in data['functions'])
PY
count=$((count + 1))

echo "L001_CASES=$count"
