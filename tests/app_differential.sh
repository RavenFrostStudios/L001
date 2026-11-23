#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
if [[ ${L001_TEST_COMPILER+x} ]]; then
    compiler="$L001_TEST_COMPILER"
    [[ -f "$compiler" && -x "$compiler" ]] || {
        echo 'app differential: supplied test compiler is not an executable file' >&2
        exit 1
    }
else
    compiler="$tmp/l001c"
    bash "$root/tests/build_compiler.sh" "$compiler"
fi
python3 "$root/tests/app_differential.py" --compiler "$compiler" --cc "${L001_TEST_CC:-gcc}"
