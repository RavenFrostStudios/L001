#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
compiler="${L001_TEST_COMPILER:-$tmp/l001c}"
if [[ ! -f "$compiler" ]]; then
    bash "$root/tests/build_compiler.sh" "$compiler"
fi
L001_TEST_COMPILER="$compiler" python3 "$root/tests/agent_comparison.py"
