#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
# Fixture probes only: no real gates, CI requests, or provider calls.
python3 "$root/tests/external/reconcile_selftest.py"
