#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
# Fixture probes only, never a recursive invocation of the real aggregate.
python3 "$root/tests/external/local_suite_selftest.py"
