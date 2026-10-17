#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
workspace="$(mktemp -d "$root/build/seed-suite-XXXXXXXX")"
bash "$root/tests/build_compiler.sh" "$workspace/l001c"
python3 "$root/tests/seed_compiler.py" --root "$root" --workspace "$workspace" \
    --compiler "$workspace/l001c" --cc "${L001_TEST_CC:-gcc}"
