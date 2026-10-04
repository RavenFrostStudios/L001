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

"$tmp/l001c" capabilities --json >"$tmp/capabilities.json"
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/capabilities-report-v1.json" \
    "$tmp/capabilities.json" "$root/schemas/capabilities-v1.json"
python3 - "$tmp/capabilities.json" "$root/schemas/capabilities-v1.json" <<'PY'
import json, pathlib, sys
actual, snapshot = (json.loads(pathlib.Path(p).read_text()) for p in sys.argv[1:])
assert actual == snapshot
groups = [set(actual[key]) for key in ('implemented', 'experimental', 'unsupported')]
assert all(len(actual[key]) == len(groups[i]) for i, key in enumerate(('implemented', 'experimental', 'unsupported')))
assert not (groups[0] & groups[1] or groups[0] & groups[2] or groups[1] & groups[2])
assert {'capabilities_json', 'reserved_future_commands_and_keywords',
        'cst_trivia_preserving_formatter', 'versioned_checked_symbol_metadata',
        'checked_symbol_callers_layout_inspection', 'checked_function_cost_site_inspection',
        'versioned_preview_and_apply_declaration_replacement',
        'project_scoped_incremental_check_and_native_artifact_cache'} <= groups[0]
assert {'test_command', 'verify_command', 'eval_command', 'contracts',
        'formal_verification', 'general_compile_time_evaluation'} <= groups[2]
assert actual['verification']['M4'] == 'local_gcc_tooling_gate_passed_external_parity_pending'
assert actual['verification']['full_baseline'] == 'not_implemented'
assert actual['verification']['clang_lld_parity'] == 'not_verified'
assert 'proven' not in json.dumps(actual)
PY
count=$((count + 2))

status=0
"$tmp/l001c" capabilities >"$tmp/missing-json.out" 2>"$tmp/missing-json.err" || status=$?
[[ "$status" -eq 2 && ! -s "$tmp/missing-json.out" ]]
rg -q 'requires --json' "$tmp/missing-json.err"
count=$((count + 1))

for command in test verify eval; do
    status=0
    "$tmp/l001c" "$command" --diagnostics json >"$tmp/$command.json" || status=$?
    [[ "$status" -eq 2 ]]
    python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" \
        "$tmp/$command.json"
    python3 - "$tmp/$command.json" "$command" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert data['status'] == 2
assert len(data['diagnostics']) == 1
diagnostic = data['diagnostics'][0]
assert diagnostic['code'] == 'L001-UNSUPPORTED-001'
assert sys.argv[2] in diagnostic['message'] and 'not implemented' in diagnostic['message']
assert 'proof' not in json.dumps(data).lower()
PY
    count=$((count + 1))
done

for word in requires ensures invariant old result test property comptime verify; do
    printf 'module future;\n%s fn main() -> I32 { return 0; }\n' "$word" >"$tmp/future.l001"
    status=0
    "$tmp/l001c" emit "$tmp/future.l001" -o "$tmp/future.c" \
        --diagnostics json >"$tmp/future.json" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/future.c" ]]
    python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" \
        "$tmp/future.json"
    python3 - "$tmp/future.json" "$word" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
errors = data['diagnostics']
assert data['status'] == 1
assert any(item['code'] == 'L001-SYN-005' and sys.argv[2] in item['message']
           and item['span']['end'] > item['span']['start'] for item in errors)
assert 'generated_c' not in data or data['generated_c'] is None
PY
    count=$((count + 1))
    printf 'module future;\nfn main() -> I32 { return %s; }\n' "$word" >"$tmp/future-expr.l001"
    status=0
    "$tmp/l001c" check "$tmp/future-expr.l001" --diagnostics json \
        >"$tmp/future-expr.json" || status=$?
    [[ "$status" -eq 1 ]]
    python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" \
        "$tmp/future-expr.json"
    python3 - "$tmp/future-expr.json" "$word" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert any(item['code'] == 'L001-SYN-005' and sys.argv[2] in item['message']
           for item in data['diagnostics'])
PY
    count=$((count + 1))
done

target="$tmp/project/src/app/lib.l001"
cp "$target" "$tmp/original.l001"
sed -i 's/return value + value;/return value+value;/' "$target"
cp "$target" "$tmp/unformatted.l001"
status=0
"$tmp/l001c" fmt "$target" --check >"$tmp/fmt-check.out" 2>"$tmp/fmt-check.err" || status=$?
[[ "$status" -eq 1 ]]
cmp "$target" "$tmp/unformatted.l001"
count=$((count + 1))
"$tmp/l001c" fmt "$target" >"$tmp/fmt.out"
"$tmp/l001c" fmt "$target" --check >"$tmp/fmt-again.out"
cmp "$target" "$tmp/original.l001"
count=$((count + 1))

"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/before.json"
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/symbol-metadata-v1.json" \
    "$tmp/before.json"
"$tmp/l001c" inspect symbol app.lib.twice "$tmp/project" --json >"$tmp/symbol-before.json"
"$tmp/l001c" inspect callers app.lib.twice "$tmp/project" --json >"$tmp/callers-before.json"
"$tmp/l001c" inspect cost app.lib.twice "$tmp/project" --json >"$tmp/cost.json"
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/inspection-v1.json" \
    "$tmp/symbol-before.json" "$tmp/callers-before.json" "$tmp/cost.json"
count=$((count + 2))

python3 - "$tmp/before.json" "$tmp/request.json" "$target" <<'PY'
import json, pathlib, sys
metadata = json.loads(pathlib.Path(sys.argv[1]).read_text())
item = next(x for x in metadata['functions'] if x['qualified_name'] == 'app.lib.twice')
source = pathlib.Path(sys.argv[3]).read_text()
replacement = source[source.index('pub fn twice'):].replace(
    'return value + value;', 'return value + value + 1;')
pathlib.Path(sys.argv[2]).write_text(json.dumps({
    'schema_version': 1, 'document': 'src/app/lib.l001',
    'expected_hash': item['document_hash'], 'symbol': 'app.lib.twice',
    'replacement': replacement, 'apply': True,
}))
PY
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/edit-request-v1.json" \
    "$tmp/request.json"
cp "$target" "$tmp/before-edit.l001"
"$tmp/l001c" edit "$tmp/request.json" "$tmp/project" --json >"$tmp/apply.json"
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/edit-response-v1.json" \
    "$tmp/apply.json"
python3 - "$tmp/apply.json" "$target" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['status'] == 'applied' and report['applied'] is True
assert pathlib.Path(sys.argv[2]).read_text().count('return value + value + 1;') == 1
PY
count=$((count + 2))

cp "$target" "$tmp/applied.l001"
status=0
"$tmp/l001c" edit "$tmp/request.json" "$tmp/project" --json >"$tmp/stale.json" || status=$?
[[ "$status" -eq 1 ]]
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/edit-response-v1.json" \
    "$tmp/stale.json"
cmp "$target" "$tmp/applied.l001"
python3 - "$tmp/stale.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['error']['code'] == 'L001-EDIT-002' and report['applied'] is False
PY
count=$((count + 1))

"$tmp/l001c" check "$tmp/project" --dump-metadata >"$tmp/after.json"
"$tmp/l001c" inspect symbol app.lib.twice "$tmp/project" --json >"$tmp/symbol-after.json"
"$tmp/l001c" inspect callers app.lib.twice "$tmp/project" --json >"$tmp/callers-after.json"
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/symbol-metadata-v1.json" \
    "$tmp/after.json"
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/inspection-v1.json" \
    "$tmp/symbol-after.json" "$tmp/callers-after.json"
python3 - "$tmp" <<'PY'
import json, pathlib, sys
root = pathlib.Path(sys.argv[1])
load = lambda name: json.loads((root / name).read_text())
before = next(x for x in load('before.json')['functions'] if x['qualified_name'] == 'app.lib.twice')
after = next(x for x in load('after.json')['functions'] if x['qualified_name'] == 'app.lib.twice')
assert before['symbol_id'] == after['symbol_id']
assert before['interface_hash'] == after['interface_hash']
assert before['body_hash'] != after['body_hash']
assert load('symbol-after.json')['result']['summary']['symbol_id'] == after['symbol_id']
assert load('callers-before.json')['result']['callers'] == load('callers-after.json')['result']['callers']
assert 'proven' not in json.dumps(load('after.json'))
PY
count=$((count + 2))

echo "L001_CASES=$count"
