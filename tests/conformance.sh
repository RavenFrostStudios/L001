#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
trap 'echo "conformance command failed at line $LINENO: $BASH_COMMAND" >&2' ERR

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"

count="$(python3 "$root/tests/conformance_design.py" "$root")"
[[ "$count" =~ ^[1-9][0-9]*$ ]]

make_project() {
    local name="$1" project="$tmp/projects/$1"
    mkdir -p "$project/src"
    cp "$root/tests/fixtures/conformance/$name.l001" "$project/src/main.l001"
    printf '[project]\nname = "conformance"\nlanguage = "0.1"\nentry = "src/main.l001"\n' \
        >"$project/l001.toml"
}

run_binary() {
    local binary="$1" work="$2" expected_status="$3" expected_out="$4"
    local status=0
    (cd "$work" && "$binary") >"$tmp/program.out" 2>"$tmp/program.err" || status=$?
    [[ "$status" -eq "$expected_status" ]]
    printf '%s' "$expected_out" >"$tmp/expected.out"
    cmp "$tmp/expected.out" "$tmp/program.out"
    if [[ -s "$tmp/program.err" ]]; then
        echo "unexpected program stderr: $binary" >&2
        sed -n '1,20p' "$tmp/program.err" >&2
        return 1
    fi
    count=$((count + 1))
}

for name in scalar record array error enum independent_numeric independent_aggregate; do
    make_project "$name"
    project="$tmp/projects/$name"
    status=0
    "$tmp/l001c" check "$project" --diagnostics json >"$tmp/$name-check.json" || status=$?
    if [[ "$status" -ne 0 ]]; then
        echo "positive conformance check failed: $name" >&2
        sed -n '1,8p' "$tmp/$name-check.json" >&2
        exit 1
    fi
    python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" \
        "$tmp/$name-check.json"
    python3 - "$tmp/$name-check.json" <<'PY'
import json, pathlib, sys
report = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert report['status'] == 0 and report['diagnostics'] == []
PY
    count=$((count + 1))
    for profile in debug release; do
        release=()
        if [[ "$profile" == release ]]; then release=(--release); fi
        binary="$tmp/$name-$profile"
        "$tmp/l001c" build "$project" -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${release[@]}" \
            >"$tmp/$name-$profile-build.out"
        [[ -x "$binary" && -s "$binary.build.json" ]]
        count=$((count + 1))
        if [[ "$name" == scalar ]]; then
            run_binary "$binary" "$tmp" 0 $'100\n'
        elif [[ "$name" == error ]]; then
            mkdir -p "$tmp/error-work"
            printf 'abc' >"$tmp/error-work/input.txt"
            run_binary "$binary" "$tmp/error-work" 0 $'3\n'
            count=$((count + 1))
            mv "$tmp/error-work/input.txt" "$tmp/input-saved.txt"
            run_binary "$binary" "$tmp/error-work" 1 $'2\n'
            mv "$tmp/input-saved.txt" "$tmp/error-work/input.txt"
        else
            run_binary "$binary" "$tmp" 0 ''
        fi
    done
done

for name in negative_scalar negative_record negative_array negative_error negative_enum; do
    make_project "$name"
    project="$tmp/projects/$name"
    status=0
    "$tmp/l001c" check "$project" --diagnostics json >"$tmp/$name.json" || status=$?
    [[ "$status" -eq 1 ]]
    python3 "$root/tests/validate_diagnostics.py" "$root/schemas/diagnostics-v1.json" \
        "$tmp/$name.json"
    python3 - "$name" "$tmp/$name.json" "$project/src/main.l001" <<'PY'
import json, pathlib, sys
name = sys.argv[1]
report = json.loads(pathlib.Path(sys.argv[2]).read_text())
source = pathlib.Path(sys.argv[3]).read_bytes()
expected = {
    'negative_scalar': ('L001-TYPE-001', b'1', 4),
    'negative_record': ('L001-CHECK-001', b'Player { health: 10 }', 6),
    'negative_array': ('L001-TYPE-001', b'Array<Text>', 4),
    'negative_error': ('L001-CHECK-001', b'outcome()', 6),
    'negative_enum': ('L001-CHECK-001',
                      b'match choice {\n        Choice.A => { return 0; },\n    }', 7),
}[name]
assert report['status'] == 1 and len(report['diagnostics']) == 1
diagnostic = report['diagnostics'][0]
span = diagnostic['span']
assert diagnostic['code'] == expected[0] and diagnostic['category'] == 'source'
assert source[span['start']:span['end']] == expected[1], name
assert span['line'] == expected[2] and span['start'] < span['end']
before = source[:span['start']]
assert span['line'] == before.count(b'\n') + 1
assert span['column'] == len(before.rsplit(b'\n', 1)[-1]) + 1
through_end = source[:span['end']]
assert span['end_line'] == through_end.count(b'\n') + 1
assert span['end_column'] == len(through_end.rsplit(b'\n', 1)[-1]) + 1
PY
    count=$((count + 1))
    status=0
    "$tmp/l001c" emit "$project" --diagnostics json >"$tmp/$name-emit.json" || status=$?
    [[ "$status" -eq 1 ]]
    python3 - "$tmp/$name.json" "$tmp/$name-emit.json" <<'PY'
import json, pathlib, sys
checked, emitted = (json.loads(pathlib.Path(path).read_text()) for path in sys.argv[1:])
assert emitted['status'] == 1 and emitted['diagnostics'] == checked['diagnostics']
assert not emitted.get('generated_c')
PY
    count=$((count + 1))
done

echo "L001_CASES=$count"
