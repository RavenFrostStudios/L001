#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root"
if (( $# == 0 )); then
    set -- --report build/agent-comparison-02/summary.json
fi
python3 benchmarks/agent/comparison.py verify "$@"
