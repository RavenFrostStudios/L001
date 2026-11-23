#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
python3 "$root/tests/model_checkpoint_receipts.py"
