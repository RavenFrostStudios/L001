#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
manifest="${L001_EVIDENCE_MANIFEST:-$root/docs/evidence/gates-v1.json}"
plan="${L001_EVIDENCE_PLAN:-$root/tests/external/cmake-gcc.plan.json}"

# The local fallback is an installed tool environment, not a replacement for
# missing CMake/Ninja: evidence.py still probes both before any build command.
tool_bin="${L001_CMAKE_TOOL_BIN:-/tmp/l001-buildtools/bin}"
if { ! command -v cmake >/dev/null || ! command -v ninja >/dev/null; } &&
   [[ -x "$tool_bin/cmake" && -x "$tool_bin/ninja" ]]; then
    export PATH="$tool_bin:$PATH"
fi
export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-2}"

if [[ -n "${L001_EVIDENCE_WORKSPACE:-}" ]]; then
    workspace="$L001_EVIDENCE_WORKSPACE"
else
    stage_root="${L001_CMAKE_STAGE_ROOT:-$root/build/external-cmake-gcc}"
    mkdir -p "$stage_root"
    workspace="$(mktemp -d "$stage_root/run-XXXXXXXX")"
    cp -a -- "$root/CMakeLists.txt" "$root/CMakePresets.json" \
        "$root/compiler" "$workspace/"
fi

python3 "$root/tests/external/evidence.py" run \
    --manifest "$manifest" --plan "$plan" --workspace "$workspace"
python3 "$root/tests/external/evidence.py" validate \
    --manifest "$manifest" --require-passed l001-cmake-gcc
