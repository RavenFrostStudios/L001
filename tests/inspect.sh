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

validate() {
    python3 "$root/tests/validate_diagnostics.py" "$root/schemas/inspection-v1.json" "$1"
    count=$((count + 1))
}

"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/metadata.json"
"$tmp/l001c" inspect symbol app.lib.twice "$tmp/project" --json >"$tmp/symbol.json"
validate "$tmp/symbol.json"
python3 - "$tmp/symbol.json" "$tmp/metadata.json" <<'PY'
import json, pathlib, sys
query, metadata = (json.loads(pathlib.Path(p).read_text()) for p in sys.argv[1:])
item = query['result']['summary']
original = next(x for x in metadata['functions'] if x['qualified_name'] == 'app.lib.twice')
assert query['status'] == 'ok' and query['result']['body'] is None
assert item['symbol_id'] == original['symbol_id']
assert item['interface_hash'] == original['interface_hash']
assert item['parameters'][0]['ownership'] == 'copy'
assert not query['truncation']['truncated']
PY
count=$((count + 1))

"$tmp/l001c" inspect callers app.lib.twice "$tmp/project" --json >"$tmp/callers.json"
validate "$tmp/callers.json"
python3 - "$tmp/callers.json" <<'PY'
import json, pathlib, sys
query = json.loads(pathlib.Path(sys.argv[1]).read_text())
calls = query['result']['callers']
assert len(calls) == 1 and calls[0]['caller'] == 'app.main'
source = pathlib.Path(calls[0]['source_file']).read_bytes()
span = calls[0]['source_span']
assert source[span['start']:span['end']] == b'app.lib.twice(4)'
assert span['line'] == 6 and span['column'] > 1
PY
count=$((count + 1))

python3 - "$tmp/project/src/main.l001" <<'PY'
import pathlib, sys
path = pathlib.Path(sys.argv[1])
source = path.read_text()
source = source.replace('fn main() -> I32 {',
    'fn main() -> I32 {\n    // app.lib.twice(99) is only a comment.\n'
    '    let decoy: Text = "app.lib.twice(88)";')
path.write_text(source)
PY
"$tmp/l001c" inspect callers app.lib.twice "$tmp/project" --json >"$tmp/decoy.json"
validate "$tmp/decoy.json"
python3 - "$tmp/decoy.json" <<'PY'
import json, pathlib, sys
calls = json.loads(pathlib.Path(sys.argv[1]).read_text())['result']['callers']
assert len(calls) == 1
span = calls[0]['source_span']
source = pathlib.Path(calls[0]['source_file']).read_bytes()
assert source[span['start']:span['end']] == b'app.lib.twice(4)'
PY
count=$((count + 1))

"$tmp/l001c" inspect layout app.lib.Pair "$tmp/project" --json >"$tmp/record.json"
"$tmp/l001c" inspect layout app.lib.Choice "$tmp/project" --json >"$tmp/enum.json"
"$tmp/l001c" inspect layout I32 "$tmp/project" --json >"$tmp/scalar.json"
"$tmp/l001c" inspect layout Text "$tmp/project" --json >"$tmp/text.json"
validate "$tmp/record.json"
validate "$tmp/enum.json"
validate "$tmp/scalar.json"
validate "$tmp/text.json"
python3 - "$tmp/record.json" "$tmp/enum.json" "$tmp/scalar.json" "$tmp/text.json" <<'PY'
import json, pathlib, sys
record, enum, scalar, text = (json.loads(pathlib.Path(p).read_text())['result']
                              for p in sys.argv[1:])
assert record['kind'] == 'record' and (record['size'], record['alignment']) == (8, 4)
assert record['fields'] == [{'name': 'left', 'offset': 0}, {'name': 'right', 'offset': 4}]
assert enum['kind'] == 'enum' and enum['tag_offset'] == 0
assert enum['payload_offset'] == 4 and len(enum['variants']) == 2
assert scalar['kind'] == 'scalar' and (scalar['size'], scalar['alignment']) == (4, 4)
assert text['kind'] == 'text' and (text['size'], text['alignment']) == (24, 8)
for item in [record, enum, scalar, text]:
    assert item['target_model'] == 'c17-pointer64-align8-v1'
    assert item['public_abi'] is False
PY
count=$((count + 1))

"$tmp/l001c" inspect layout 'Array<Packet>' \
    "$root/tests/fixtures/layout/aggregates.l001" --json >"$tmp/array.json"
validate "$tmp/array.json"
python3 - "$tmp/array.json" <<'PY'
import json, pathlib, sys
item = json.loads(pathlib.Path(sys.argv[1]).read_text())['result']
assert item['kind'] == 'array' and item['ownership'] == 'owned'
assert (item['size'], item['alignment']) == (24, 8)
assert item['fields'] == [{'name': 'data', 'offset': 0},
                          {'name': 'length', 'offset': 8},
                          {'name': 'capacity', 'offset': 16}]
PY
count=$((count + 1))

"$tmp/l001c" inspect symbol app.main "$tmp/project" --json --body --max-body-bytes 24 \
    >"$tmp/body.json"
validate "$tmp/body.json"
python3 - "$tmp/body.json" <<'PY'
import json, pathlib, sys
query = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert query['result']['body'].startswith('{')
assert len(query['result']['body'].encode()) <= 24
assert query['result']['body_truncated'] is True
assert 'body_bytes' in query['truncation']['reasons']
PY
count=$((count + 1))

"$tmp/l001c" inspect symbol app.main "$root/tests/fixtures/m3_integration/project" \
    --json --depth 2 --max-items 1 >"$tmp/expanded.json"
validate "$tmp/expanded.json"
python3 - "$tmp/expanded.json" <<'PY'
import json, pathlib, sys
query = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert query['result']['body'] is None
assert len(query['result']['expanded']) == 1
assert query['truncation']['truncated'] is True
assert 'item_limit' in query['truncation']['reasons']
assert query['truncation']['omitted_at_least'] >= 1
PY
count=$((count + 1))

python3 - "$tmp/project/src/main.l001" <<'PY'
import pathlib, sys
path = pathlib.Path(sys.argv[1])
source = path.read_text()
assert source.count('app.lib.twice(4)') == 1
path.write_text(source.replace('app.lib.twice(4)',
    'app.lib.twice(4) + app.lib.twice(5)'))
PY
"$tmp/l001c" inspect callers app.lib.twice "$tmp/project" --json --max-items 1 \
    >"$tmp/callers-truncated.json"
validate "$tmp/callers-truncated.json"
python3 - "$tmp/callers-truncated.json" <<'PY'
import json, pathlib, sys
query = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert len(query['result']['callers']) == 1
assert query['truncation']['truncated'] is True
assert query['truncation']['omitted_at_least'] == 1
PY
count=$((count + 1))

for kind in symbol callers layout; do
    status=0
    "$tmp/l001c" inspect "$kind" app.lib.missing "$tmp/project" --json \
        >"$tmp/unknown-$kind.json" || status=$?
    [[ "$status" -eq 1 ]]
    validate "$tmp/unknown-$kind.json"
    python3 - "$tmp/unknown-$kind.json" <<'PY'
import json, pathlib, sys
query = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert query['status'] == 'error' and query['result'] is None
assert query['error']['code'] == 'L001-QUERY-001'
PY
    count=$((count + 1))
done

status=0
"$tmp/l001c" inspect symbol twice "$tmp/project" --json >"$tmp/unqualified.json" || status=$?
[[ "$status" -eq 1 ]]
validate "$tmp/unqualified.json"
count=$((count + 1))

for kind in hir mir c; do
    "$tmp/l001c" emit "$root/examples/m0_exit.l001" --kind "$kind" >"$tmp/emit-$kind.txt"
    [[ -s "$tmp/emit-$kind.txt" ]]
    count=$((count + 1))
done
rg -q '^l001-hir-v1$' "$tmp/emit-hir.txt"
rg -q '^.*call @.*symbol=' "$tmp/emit-hir.txt"
rg -q '^l001-mir-v1 target=' "$tmp/emit-mir.txt"
rg -q '^  block 1 parameters=' "$tmp/emit-mir.txt"
rg -q '^    terminator return' "$tmp/emit-mir.txt"
rg -q '#include|int main\(' "$tmp/emit-c.txt"
count=$((count + 1))

"$tmp/l001c" emit "$root/examples/m0_exit.l001" --kind hir --diagnostics json \
    >"$tmp/hir-envelope.json" 2>"$tmp/hir-envelope.err"
"$tmp/l001c" emit "$root/examples/m0_exit.l001" --kind mir --diagnostics json \
    >"$tmp/mir-envelope.json" 2>"$tmp/mir-envelope.err"
[[ ! -s "$tmp/hir-envelope.err" && ! -s "$tmp/mir-envelope.err" ]]
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" \
    "$tmp/hir-envelope.json" "$tmp/mir-envelope.json"
python3 - "$tmp/hir-envelope.json" "$tmp/mir-envelope.json" <<'PY'
import json, pathlib, sys
hir, mir = (json.loads(pathlib.Path(p).read_text()) for p in sys.argv[1:])
assert hir['generated_hir'].startswith('l001-hir-v1\n')
assert mir['generated_mir'].startswith('l001-mir-v1 target=')
assert hir['status'] == mir['status'] == 0
PY
count=$((count + 1))

"$tmp/l001c" inspect symbol app.lib.twice "$tmp/project" --json --diagnostics json \
    >"$tmp/inspection-envelope.json" 2>"$tmp/inspection-envelope.err"
[[ ! -s "$tmp/inspection-envelope.err" ]]
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" \
    "$tmp/inspection-envelope.json"
python3 - "$tmp/inspection-envelope.json" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert data['status'] == 0 and data['inspection']['status'] == 'ok'
PY
count=$((count + 1))

status=0
"$tmp/l001c" emit "$root/examples/m0_exit.l001" --kind unknown \
    >"$tmp/bad-kind.out" 2>"$tmp/bad-kind.err" || status=$?
[[ "$status" -eq 2 && ! -s "$tmp/bad-kind.out" ]]
rg -q '\-\-kind requires' "$tmp/bad-kind.err"
count=$((count + 1))

echo "L001_CASES=$count"
