#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
manifest="${L001_EVIDENCE_MANIFEST:-$root/docs/evidence/gates-v1.json}"
plan="${L001_EVIDENCE_PLAN:-$root/tests/external/runtime-measurements.plan.json}"

if [[ -n "${L001_EVIDENCE_WORKSPACE:-}" ]]; then
    workspace="$L001_EVIDENCE_WORKSPACE"
else
    stage_root="${L001_RUNTIME_STAGE_ROOT:-$root/build/external-runtime-measurements}"
    mkdir -p "$stage_root"
    workspace="$(mktemp -d "$stage_root/run-XXXXXXXX")"
    cp -a -- "$root/compiler" "$root/tests" "$root/benchmarks" "$workspace/"
fi

python3 "$root/tests/external/evidence.py" run \
    --manifest "$manifest" --plan "$plan" --workspace "$workspace"
python3 "$root/tests/external/evidence.py" validate \
    --manifest "$manifest" --require-passed l001-runtime-measurements
