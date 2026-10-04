#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
case "${1:-}" in
    clean-gcc) ;;
    windows-scope)
        echo "Windows scope verification belongs to l001-b06 and is not implemented" >&2
        exit 2
        ;;
    *)
        echo "usage: $0 clean-gcc|windows-scope" >&2
        exit 2
        ;;
esac

manifest="${L001_EVIDENCE_MANIFEST:-$root/docs/evidence/gates-v1.json}"
stage_root="${L001_CI_STAGE_ROOT:-$root/build/external-ci}"
mkdir -p "$stage_root"
workspace="$(mktemp -d "$stage_root/clean-gcc-XXXXXXXX")"
plan="$(python3 "$root/tests/external/ci_gate.py" prepare \
    --workspace "$workspace" --source-root "$root")"

python3 "$root/tests/external/evidence.py" run \
    --manifest "$manifest" --plan "$plan" --workspace "$workspace"
python3 "$root/tests/external/evidence.py" validate \
    --manifest "$manifest" --require-passed l001-clean-ci
