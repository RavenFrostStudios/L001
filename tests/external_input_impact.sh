#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
# Only local fixture probes; never execute a real external verifier or provider.
python3 "$root/tests/external/input_impact_selftest.py"
