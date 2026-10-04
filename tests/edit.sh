#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
cp -R "$root/tests/fixtures/metadata/project" "$tmp/project"
target="$tmp/project/src/app/lib.l001"
caller="$tmp/project/src/main.l001"
cp "$target" "$tmp/original-target"
cp "$caller" "$tmp/original-caller"
count=0

validate() {
    python3 "$root/tests/validate_diagnostics.py" "$root/schemas/edit-response-v1.json" "$1"
    count=$((count + 1))
}

"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/metadata.json"
python3 - "$tmp/metadata.json" "$tmp" <<'PY'
import json, pathlib, sys
metadata = json.loads(pathlib.Path(sys.argv[1]).read_text())
root = pathlib.Path(sys.argv[2])
item = next(x for x in metadata['functions'] if x['qualified_name'] == 'app.lib.twice')
base = dict(schema_version=1, document='src/app/lib.l001',
            expected_hash=item['document_hash'], symbol='app.lib.twice')
original = (root / 'project/src/app/lib.l001').read_text()
assert original.count('return value + value;') == 1
valid = original[original.index('pub fn twice'):].replace(
    'return value + value;', 'return value + value + 1;')
cases = {
    'preview': dict(base, replacement=valid),
    'apply': dict(base, replacement=valid, apply=True),
    'syntax': dict(base, replacement='pub fn twice(value: I32) -> I32 { return ; }', apply=True),
    'semantic': dict(base, replacement='pub fn twice(value: I32) -> I32 { return "bad"; }', apply=True),
    'dependent': dict(base, replacement='pub fn twice(value: Bool) -> Bool { return value; }', apply=True),
    'renamed': dict(base, replacement='pub fn thrice(value: I32) -> I32 { return value; }', apply=True),
}
for name, request in cases.items():
    (root / f'{name}.json').write_text(json.dumps(request))
PY
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/edit-request-v1.json" \
    "$tmp/preview.json" "$tmp/apply.json" "$tmp/syntax.json" "$tmp/semantic.json" \
    "$tmp/dependent.json" "$tmp/renamed.json"
count=$((count + 1))

"$tmp/l001c" edit "$tmp/preview.json" "$tmp/project" --json >"$tmp/preview-response.json"
validate "$tmp/preview-response.json"
cmp "$target" "$tmp/original-target"
cmp "$caller" "$tmp/original-caller"
python3 - "$tmp/preview-response.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['status'] == 'preview' and report['applied'] is False
assert report['error'] is None and report['diagnostics'] == []
assert report['symbol_id'] and report['result_hash'] != report['actual_hash']
assert report['diff']['old_text'].startswith('pub fn twice')
assert report['diff']['new_text'].startswith('pub fn twice')
assert not report['diff']['truncated']
assert set(report['rechecked_modules']) == {'app', 'app.lib'}
PY
count=$((count + 1))

for kind in syntax semantic dependent renamed; do
    status=0
    "$tmp/l001c" edit "$tmp/$kind.json" "$tmp/project" --json >"$tmp/$kind-response.json" || status=$?
    [[ "$status" -eq 1 ]]
    validate "$tmp/$kind-response.json"
    cmp "$target" "$tmp/original-target"
    cmp "$caller" "$tmp/original-caller"
    python3 - "$tmp/$kind-response.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['status'] == 'error' and report['applied'] is False
assert report['error']['code'].startswith('L001-EDIT-')
assert report['diagnostics'] == [report['error']]
PY
    count=$((count + 1))
done

"$tmp/l001c" edit "$tmp/apply.json" "$tmp/project" --json >"$tmp/apply-response.json"
validate "$tmp/apply-response.json"
python3 - "$tmp/apply-response.json" "$target" "$tmp/original-target" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
target = pathlib.Path(sys.argv[2]).read_bytes()
old = pathlib.Path(sys.argv[3]).read_bytes()
span = report['diff']
assert report['status'] == 'applied' and report['applied'] is True
assert target[:span['old_start']] == old[:span['old_start']]
assert target.endswith(old[span['old_end']:])
assert target.count(b'return value + value + 1;') == 1
assert report['result_hash'] != report['actual_hash']
assert set(report['rechecked_modules']) == {'app', 'app.lib'}
PY
cmp "$caller" "$tmp/original-caller"
cp "$target" "$tmp/applied-target"
"$tmp/l001c" check "$tmp/project"
count=$((count + 2))

status=0
"$tmp/l001c" edit "$tmp/apply.json" "$tmp/project" --json >"$tmp/stale-response.json" || status=$?
[[ "$status" -eq 1 ]]
validate "$tmp/stale-response.json"
cmp "$target" "$tmp/applied-target"
python3 - "$tmp/stale-response.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['error']['code'] == 'L001-EDIT-002'
assert report['applied'] is False
PY
count=$((count + 1))

"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/after-metadata.json"
python3 - "$tmp" <<'PY'
import json, pathlib, sys
root = pathlib.Path(sys.argv[1])
item = json.loads((root / 'preview.json').read_text())
metadata = json.loads((root / 'after-metadata.json').read_text())
item['expected_hash'] = next(x['document_hash'] for x in metadata['functions']
                             if x['qualified_name'] == 'app.lib.twice')
item['replacement'] = 'pub fn twice(value: I32) -> I32 {\n' + ('    // comment\n' * 300) + '    return value + value;\n}'
(root / 'long.json').write_text(json.dumps(item))
PY
"$tmp/l001c" edit "$tmp/long.json" "$tmp/project" --json >"$tmp/long-response.json"
validate "$tmp/long-response.json"
cmp "$target" "$tmp/applied-target"
python3 - "$tmp/long-response.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['status'] == 'preview' and report['applied'] is False
assert report['diff']['truncated'] is True
assert len(report['diff']['new_text'].encode()) <= 4096
PY
count=$((count + 1))

"$tmp/l001c" edit "$tmp/long.json" "$tmp/project" --diagnostics json \
    >"$tmp/json-mode-response.json"
validate "$tmp/json-mode-response.json"
cmp "$target" "$tmp/applied-target"
python3 - "$tmp/json-mode-response.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['status'] == 'preview'
PY
count=$((count + 1))

printf '{"schema_version":1,"schema_version":1}\n' >"$tmp/malformed.json"
status=0
"$tmp/l001c" edit "$tmp/malformed.json" "$tmp/project" --json \
    >"$tmp/malformed-response.json" || status=$?
[[ "$status" -eq 1 ]]
validate "$tmp/malformed-response.json"
cmp "$target" "$tmp/applied-target"
python3 - "$tmp/malformed-response.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['error']['code'] == 'L001-EDIT-001'
assert report['applied'] is False
PY
count=$((count + 1))

c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -I"$root/compiler" \
    "$root/tests/edit_atomic_test.cpp" "$root/compiler/edit.cpp" \
    "$root/compiler/source.cpp" -o "$tmp/edit-atomic-test"
"$tmp/edit-atomic-test" "$tmp/race.l001"
count=$((count + 1))

echo "L001_CASES=$count"
