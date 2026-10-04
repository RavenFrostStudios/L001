#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
if [[ -z "${L001_TEST_COMPILER:-}" ]]; then
    tmp="$(mktemp -d)"
    trap 'rm -rf "$tmp"' EXIT
    bash "$root/tests/build_compiler.sh" "$tmp/l001c"
    export L001_TEST_COMPILER="$tmp/l001c"
fi
python3 "$root/tests/local_handoff.py"
