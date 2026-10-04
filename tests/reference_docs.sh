#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"

"$tmp/l001c" capabilities --json >"$tmp/capabilities.json"
python3 "$root/tests/validate_diagnostics.py" \
    "$root/schemas/capabilities-report-v1.json" "$tmp/capabilities.json" \
    "$root/schemas/capabilities-v1.json"
report="$(python3 "$root/tests/reference_docs.py" "$root" "$tmp/capabilities.json")"
mapfile -t lines <<<"$report"
[[ "${lines[0]}" =~ ^[1-9][0-9]*$ ]]
count="${lines[0]}"
case_number=0
for example in "${lines[@]:1}"; do
    [[ -n "$example" ]]
    "$tmp/l001c" check "$root/$example" --diagnostics json \
        >"$tmp/example-$case_number.json"
    python3 "$root/tests/validate_diagnostics.py" \
        "$root/schemas/diagnostics-v1.json" "$tmp/example-$case_number.json"
    python3 - "$tmp/example-$case_number.json" <<'PY'
import json, pathlib, sys
data = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert data['status'] == 0 and data['diagnostics'] == []
PY
    count=$((count + 1))
    case_number=$((case_number + 1))
done

echo "L001_CASES=$count"
