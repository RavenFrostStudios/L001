#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
failure_dir="${L001_FUZZ_FAILURE_DIR:-$root/tests/failures/differential}"

report="$(python3 "$root/tests/differential_fuzz.py" \
    --compiler "$tmp/l001c" --work "$tmp/smoke" \
    --failure-dir "$failure_dir" --mode smoke)"
[[ "$report" == *"DIFFERENTIAL_SEEDS=104729,65537,20260927,314159,271828,8675309"* ]]
[[ "$report" == *"MALFORMED_SEEDS=2631,48879"* ]]
rg -q '^TIMEOUTS=0$' <<<"$report"
smoke_cases=0
reports=0
while IFS= read -r line; do
    if [[ "$line" == L001_CASES=* ]]; then
        reports=$((reports + 1))
        [[ "$line" =~ ^L001_CASES=([1-9][0-9]*)$ ]]
        smoke_cases="${BASH_REMATCH[1]}"
    else
        printf '%s\n' "$line"
    fi
done <<<"$report"
[[ "$reports" -eq 1 && "$smoke_cases" -gt 0 ]]

oracle_status=0
oracle_report="$(python3 "$root/tests/differential_fuzz.py" \
    --compiler "$tmp/l001c" --work "$tmp/inject-oracle" \
    --failure-dir "$tmp/injected" --mode inject-oracle)" || oracle_status=$?
parser_status=0
parser_report="$(python3 "$root/tests/differential_fuzz.py" \
    --compiler "$tmp/l001c" --work "$tmp/inject-parser" \
    --failure-dir "$tmp/injected" --mode inject-parser)" || parser_status=$?
[[ "$oracle_status" -eq 1 && "$parser_status" -eq 1 ]]
[[ "$oracle_report" == INJECTED_FAULT_CAUGHT=oracle* ]]
[[ "$parser_report" == INJECTED_FAULT_CAUGHT=parser* ]]
python3 - "$tmp/injected" <<'PY'
import json, pathlib, sys
directory = pathlib.Path(sys.argv[1])
metadata = [json.loads(path.read_text()) for path in directory.glob('*.json')]
assert len(metadata) == 2
assert {item['injection'] for item in metadata} == {'oracle', 'parser'}
assert {item['kind'] for item in metadata} == {'oracle_mismatch', 'unexpected_accept'}
for item in metadata:
    assert 0 < item['minimized_bytes'] < item['original_bytes'] <= 2048
    assert 0 < item['minimization_attempts'] <= 8
assert len(list(directory.glob('*.l001'))) == 4
PY
echo "INJECTION_CASES=2"
echo "L001_CASES=$((smoke_cases + 2))"
