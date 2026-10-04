#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
cp -R "$root/tests/fixtures/invalidation/project" "$tmp/project"
cp "$root/tests/fixtures/invalidation/cc-wrapper.sh" "$tmp/cc-wrapper"
chmod +x "$tmp/cc-wrapper"
export L001_WRAPPER_LOG="$tmp/wrapper.log"
touch "$L001_WRAPPER_LOG"
count=0

validate() {
    python3 "$root/tests/validate_diagnostics.py" "$root/schemas/invalidation-v1.json" "$1"
    count=$((count + 1))
}

"$tmp/l001c" check "$tmp/project" --diagnostics json >"$tmp/clean.json"
"$tmp/l001c" check "$tmp/project" --incremental --dump-invalidation >"$tmp/first.json"
validate "$tmp/first.json"
python3 - "$tmp/first.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['cache_hit'] is False and report['context_changed'] is True
assert set(report['invalidated_modules']) == {'app', 'app.lib'}
assert set(report['rechecked_modules']) == {'app', 'app.lib'}
assert report['proof_status'] == 'not_reused'
PY
count=$((count + 1))

"$tmp/l001c" check "$tmp/project" --incremental --dump-invalidation >"$tmp/hit.json"
validate "$tmp/hit.json"
python3 - "$tmp/hit.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['cache_hit'] is True and report['context_changed'] is False
assert report['changed_modules'] == report['invalidated_modules'] == []
assert report['rechecked_modules'] == []
PY
count=$((count + 1))

"$tmp/l001c" check "$tmp/project" --incremental --dump-invalidation \
    --diagnostics json >"$tmp/invalidation-envelope.json"
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" \
    "$tmp/invalidation-envelope.json"
python3 - "$tmp/invalidation-envelope.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['status'] == 0 and report['diagnostics'] == []
assert report['invalidation']['cache_hit'] is True
PY
count=$((count + 1))

"$tmp/l001c" check "$tmp/project" --incremental --diagnostics json >"$tmp/incremental.json"
cmp "$tmp/clean.json" "$tmp/incremental.json"
count=$((count + 1))

python3 - "$tmp/project/src/app/lib.l001" <<'PY'
import pathlib, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text()
assert text.count('return value + value;') == 1
path.write_text(text.replace('return value + value;', 'return value + value + 0;'))
PY
"$tmp/l001c" check "$tmp/project" --incremental --dump-invalidation >"$tmp/private.json"
validate "$tmp/private.json"
python3 - "$tmp/private.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['cache_hit'] is False and report['context_changed'] is False
assert report['changed_modules'] == ['app.lib']
assert report['interface_changed_modules'] == []
assert report['body_changed_modules'] == ['app.lib']
assert report['invalidated_modules'] == ['app.lib']
assert set(report['rechecked_modules']) == {'app', 'app.lib'}
PY
count=$((count + 1))

"$tmp/l001c" check "$tmp/project" --incremental --diagnostics json >"$tmp/private-inc.json"
"$tmp/l001c" check "$tmp/project" --diagnostics json >"$tmp/private-clean.json"
cmp "$tmp/private-inc.json" "$tmp/private-clean.json"
count=$((count + 1))

python3 - "$tmp/project/src/app/lib.l001" <<'PY'
import pathlib, sys
path = pathlib.Path(sys.argv[1])
path.write_text(path.read_text() + '\npub fn identity(value: I32) -> I32 { return value; }\n')
PY
"$tmp/l001c" check "$tmp/project" --incremental --dump-invalidation >"$tmp/public.json"
validate "$tmp/public.json"
python3 - "$tmp/public.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['cache_hit'] is False and report['context_changed'] is False
assert report['changed_modules'] == report['interface_changed_modules'] == ['app.lib']
assert set(report['invalidated_modules']) == {'app.lib', 'app'}
assert set(report['rechecked_modules']) == {'app.lib', 'app'}
PY
count=$((count + 1))

python3 - "$tmp/project/src/app/lib.l001" <<'PY'
import pathlib, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text()
assert text.count('pub fn twice(value: I32) -> I32') == 1
path.write_text(text.replace('pub fn twice(value: I32) -> I32',
                             'pub fn twice(value: Bool) -> I32'))
PY
status_inc=0
"$tmp/l001c" check "$tmp/project" --incremental --diagnostics json >"$tmp/error-inc.json" || status_inc=$?
status_clean=0
"$tmp/l001c" check "$tmp/project" --diagnostics json >"$tmp/error-clean.json" || status_clean=$?
[[ "$status_inc" -eq 1 && "$status_clean" -eq 1 ]]
cmp "$tmp/error-inc.json" "$tmp/error-clean.json"
python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" \
    "$tmp/error-inc.json" "$tmp/error-clean.json"
count=$((count + 1))

cp "$root/tests/fixtures/invalidation/project/src/app/lib.l001" \
    "$tmp/project/src/app/lib.l001"
out="$tmp/native"
"$tmp/l001c" build "$tmp/project" -o "$out" --cc "$tmp/cc-wrapper"
cp "$out" "$tmp/clean-binary"
cp "$out.c" "$tmp/clean-c"
cp "$out.build.json" "$tmp/clean-build-json"
"$tmp/l001c" build "$tmp/project" -o "$out" --cc "$tmp/cc-wrapper" \
    --incremental --dump-invalidation >"$tmp/build-first.json"
validate "$tmp/build-first.json"
python3 - "$tmp/build-first.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['cache_hit'] is False and set(report['rechecked_modules']) == {'app', 'app.lib'}
PY
count=$((count + 1))
compiles_before="$(wc -l <"$L001_WRAPPER_LOG")"
"$tmp/l001c" build "$tmp/project" -o "$out" --cc "$tmp/cc-wrapper" \
    --incremental --dump-invalidation >"$tmp/build-hit.json"
validate "$tmp/build-hit.json"
python3 - "$tmp/build-hit.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['cache_hit'] is True and report['changed_modules'] == []
assert set(report['rechecked_modules']) == {'app', 'app.lib'}
assert report['proof_status'] == 'not_reused'
PY
[[ "$(wc -l <"$L001_WRAPPER_LOG")" -eq "$compiles_before" ]]
cmp "$out" "$tmp/clean-binary"
cmp "$out.c" "$tmp/clean-c"
cmp "$out.build.json" "$tmp/clean-build-json"
count=$((count + 2))

L001_CACHE_RUNTIME_EPOCH=changed "$tmp/l001c" build "$tmp/project" -o "$out" \
    --cc "$tmp/cc-wrapper" --incremental --dump-invalidation >"$tmp/runtime.json"
validate "$tmp/runtime.json"
python3 - "$tmp/runtime.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['cache_hit'] is False and report['context_changed'] is True
assert set(report['invalidated_modules']) == {'app', 'app.lib'}
PY
[[ "$(wc -l <"$L001_WRAPPER_LOG")" -eq "$((compiles_before + 1))" ]]
count=$((count + 1))

"$tmp/l001c" build "$tmp/project" -o "$out" --cc "$tmp/cc-wrapper" \
    --incremental --release --dump-invalidation >"$tmp/release.json"
validate "$tmp/release.json"
python3 - "$tmp/release.json" "$out.build.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
build = json.loads(pathlib.Path(sys.argv[2]).read_text())
assert report['cache_hit'] is False and report['context_changed'] is True
assert build['profile'] == 'release' and '-O2' in build['flags']
PY
[[ "$(wc -l <"$L001_WRAPPER_LOG")" -eq "$((compiles_before + 2))" ]]
count=$((count + 1))

"$tmp/l001c" build "$tmp/project" -o "$out" --cc "$tmp/cc-wrapper" --incremental
python3 - "$tmp/project/src/app/lib.l001" <<'PY'
import pathlib, sys
path = pathlib.Path(sys.argv[1])
text = path.read_text()
assert text.count('return value + value;') == 1
path.write_text(text.replace('return value + value;', 'return value + value + 1;'))
PY
"$tmp/l001c" build "$tmp/project" -o "$out" --cc "$tmp/cc-wrapper" \
    --incremental --dump-invalidation >"$tmp/body-build.json"
validate "$tmp/body-build.json"
python3 - "$tmp/body-build.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['cache_hit'] is False and report['context_changed'] is False
assert report['changed_modules'] == report['body_changed_modules'] == ['app.lib']
assert report['interface_changed_modules'] == []
assert report['invalidated_modules'] == ['app.lib']
PY
cp "$out" "$tmp/changed-incremental-binary"
cp "$out.c" "$tmp/changed-incremental-c"
cp "$out.build.json" "$tmp/changed-incremental-json"
status=0
"$out" || status=$?
[[ "$status" -eq 1 ]]
"$tmp/l001c" build "$tmp/project" -o "$out" --cc "$tmp/cc-wrapper"
cmp "$out" "$tmp/changed-incremental-binary"
cmp "$out.c" "$tmp/changed-incremental-c"
cmp "$out.build.json" "$tmp/changed-incremental-json"
count=$((count + 2))

c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -I"$root/compiler" \
    "$root/tests/invalidation_graph.cpp" "$root/compiler/invalidation.cpp" \
    -o "$tmp/invalidation-graph"
"$tmp/invalidation-graph"
count=$((count + 1))

echo "L001_CASES=$count"
