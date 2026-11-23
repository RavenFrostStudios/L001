#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Deterministic fixture-only stage helper for workflow_runner.py (l001-p10-workflow-fixture-runner).

Executes one explicitly named preparation stage using local deterministic fixtures
only, writes an opaque hashed stage artifact, and supports controlled fault modes
for negative verification (fail_exit, sleep_timeout, flood_log, fake_real_pass,
bad_status_exit0, wrong_upstream_hash).
"""

import argparse
import hashlib
import json
from pathlib import Path
import sys
import time


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--stage", required=True)
    parser.add_argument("--output-artifact", type=Path, required=True)
    parser.add_argument("--upstream-sha256", default="")
    parser.add_argument("--fault", default="none")
    args = parser.parse_args()

    if args.fault == "sleep_timeout":
        time.sleep(5.0)
        return 0

    if args.fault == "flood_log":
        sys.stdout.write("X" * 100000 + "\n")
        sys.stdout.flush()

    if args.fault == "fail_exit":
        sys.stderr.write(f"injected failure in fixture stage {args.stage}\n")
        return 3

    upstream_link = args.upstream_sha256
    if args.fault == "wrong_upstream_hash":
        upstream_link = "0" * 64

    status = "fixture_passed"
    if args.fault == "bad_status_exit0":
        status = "failed"

    payload = {
        "version": 1,
        "stage": args.stage,
        "status": status,
        "evidenceClass": "real_backend_passed" if args.fault == "fake_real_pass" else "fixture_only",
        "realModelQualified": True if args.fault == "fake_real_pass" else False,
        "upstreamArtifactSha256": upstream_link,
        "metrics": {
            "fixtureStageIndex": args.stage,
            "deterministicCheck": 1,
        },
    }
    raw = (json.dumps(payload, indent=2, sort_keys=True) + "\n").encode("utf-8")
    args.output_artifact.parent.mkdir(parents=True, exist_ok=True)
    args.output_artifact.write_bytes(raw)
    print(f"STAGE_OK stage={args.stage} sha256={sha256_bytes(raw)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
