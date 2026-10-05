#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
manifest="${L001_EVIDENCE_MANIFEST:-$root/docs/evidence/gates-v1.json}"
stage_root="${L001_CLANG_STAGE_ROOT:-$root/build/external-clang-parity}"
mkdir -p "$stage_root"
workspace="$(mktemp -d "$stage_root/run-XXXXXXXX")"
plan="$(python3 "$root/tests/external/clang_parity.py" prepare \
    --workspace "$workspace" --source-root "$root")"
python3 "$root/tests/external/evidence.py" run \
    --manifest "$manifest" --plan "$plan" --workspace "$workspace"
python3 "$root/tests/external/evidence.py" validate \
    --manifest "$manifest" --require-passed l001-clang-lld
