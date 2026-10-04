#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
count=0

validate() {
    python3 "$root/tests/validate_diagnostics.py" "$root/schemas/inspection-v1.json" "$1"
    count=$((count + 1))
}

"$tmp/l001c" inspect cost array_smoke.main \
    "$root/tests/fixtures/array_runtime/smoke.l001" --json --max-items 16 >"$tmp/array.json"
validate "$tmp/array.json"
python3 - "$tmp/array.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['status'] == 'ok' and report['kind'] == 'cost'
intent = report['result']['source_intent']['sites']
lowered = report['result']['lowered_facts']['sites']
for kind, operation in [('allocation', 'array_literal'), ('growth', 'std.array.push'),
                        ('reserve', 'std.array.reserve'), ('explicit_clone', 'std.array.clone'),
                        ('mutation', 'assignment')]:
    assert any(s['kind'] == kind and s['operation'] == operation for s in intent)
for kind, operation in [('allocation', 'array_construct'), ('growth', 'array_push'),
                        ('reserve', 'array_reserve'), ('explicit_clone', 'array_clone'),
                        ('allocation', 'array_clone_storage'), ('mutation', 'array_set'),
                        ('drop', 'drop_owner')]:
    assert any(s['kind'] == kind and s['operation'] == operation for s in lowered)
for site in intent + lowered:
    if site['source_span'] is not None:
        source = pathlib.Path(site['source_file']).read_bytes()
        span = site['source_span']
        assert 0 <= span['start'] < span['end'] <= len(source)
        assert site['cost_knowledge'] == 'known_site'
assert report['result']['transitive_cost'] == {
    'time': 'unknown', 'space': 'unknown', 'allocation_count': 'unknown'}
assert report['result']['backend_observations']['status'] == 'not_collected'
assert report['result']['runtime_measurements']['status'] == 'not_run'
PY
count=$((count + 1))

"$tmp/l001c" inspect cost text_lifetime.clone_ref \
    "$root/tests/fixtures/text_runtime/lifetime.l001" --json >"$tmp/text-clone.json"
validate "$tmp/text-clone.json"
python3 - "$tmp/text-clone.json" <<'PY'
import json, pathlib, sys
result = json.loads(pathlib.Path(sys.argv[1]).read_text())['result']
intent = result['source_intent']['sites']
lowered = result['lowered_facts']['sites']
assert [(x['kind'], x['operation']) for x in intent] == [('explicit_clone', 'std.text.clone')]
assert ('explicit_clone', 'text_clone') in [(x['kind'], x['operation']) for x in lowered]
assert ('retain', 'text_retain_if_owned') in [(x['kind'], x['operation']) for x in lowered]
assert not any(x['kind'] == 'allocation' for x in intent + lowered)
span = intent[0]['source_span']
source = pathlib.Path(intent[0]['source_file']).read_bytes()
assert source[span['start']:span['end']] == b'std.text.clone(value)'
PY
count=$((count + 1))

"$tmp/l001c" inspect cost text_lifetime.main \
    "$root/tests/fixtures/text_runtime/lifetime.l001" --json --max-items 16 >"$tmp/text-main.json"
validate "$tmp/text-main.json"
python3 - "$tmp/text-main.json" <<'PY'
import json, pathlib, sys
result = json.loads(pathlib.Path(sys.argv[1]).read_text())['result']
assert any(x['kind'] == 'allocation' and x['operation'] == 'std.text.concat'
           for x in result['source_intent']['sites'])
assert any(x['kind'] == 'allocation' and x['operation'] == 'text_concat'
           for x in result['lowered_facts']['sites'])
assert any(x['kind'] == 'drop' for x in result['lowered_facts']['sites'])
PY
count=$((count + 1))

"$tmp/l001c" inspect cost array_smoke.total \
    "$root/tests/fixtures/array_runtime/smoke.l001" --json >"$tmp/traps.json"
validate "$tmp/traps.json"
python3 - "$tmp/traps.json" <<'PY'
import json, pathlib, sys
result = json.loads(pathlib.Path(sys.argv[1]).read_text())['result']
assert any(x['kind'] == 'mutation' and x['operation'] == 'assignment'
           for x in result['source_intent']['sites'])
assert any(x['kind'] == 'mutation' and x['operation'] == 'local_assignment'
           for x in result['lowered_facts']['sites'])
assert any(x['kind'] == 'trap' for x in result['lowered_facts']['sites'])
PY
count=$((count + 1))

"$tmp/l001c" inspect cost app.native.bridge \
    "$root/tests/fixtures/m3_integration/project" --json >"$tmp/native.json"
validate "$tmp/native.json"
python3 - "$tmp/native.json" <<'PY'
import json, pathlib, sys
result = json.loads(pathlib.Path(sys.argv[1]).read_text())['result']
for stage in ('source_intent', 'lowered_facts'):
    calls = [x for x in result[stage]['sites'] if x['kind'] == 'native_call']
    assert len(calls) == 1 and calls[0]['cost_knowledge'] == 'unknown_external'
    span = calls[0]['source_span']
    source = pathlib.Path(calls[0]['source_file']).read_bytes()
    assert source[span['start']:span['end']] == b'l001_integration_twice(value)'
assert all(v == 'unknown' for v in result['transitive_cost'].values())
PY
count=$((count + 1))

"$tmp/l001c" inspect cost array_smoke.main \
    "$root/tests/fixtures/array_runtime/smoke.l001" --json --max-items 1 >"$tmp/bounded.json"
validate "$tmp/bounded.json"
python3 - "$tmp/bounded.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert len(report['result']['source_intent']['sites']) == 1
assert len(report['result']['lowered_facts']['sites']) == 1
assert report['truncation']['truncated']
assert report['truncation']['reasons'] == ['item_limit']
assert report['truncation']['omitted_at_least'] >= 2
PY
count=$((count + 1))

status=0
"$tmp/l001c" inspect cost array_smoke.absent \
    "$root/tests/fixtures/array_runtime/smoke.l001" --json >"$tmp/unknown.json" || status=$?
[[ "$status" -eq 1 ]]
validate "$tmp/unknown.json"
python3 - "$tmp/unknown.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['status'] == 'error' and report['result'] is None
assert report['error']['code'] == 'L001-QUERY-001'
PY
count=$((count + 1))

echo "L001_CASES=$count"
