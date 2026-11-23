#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted whole-CLI differential comparison suite (l001-p09-app-differential)."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
APP_CMP = ROOT / "benchmarks/app_comparison"
sys.path.insert(0, str(APP_CMP))

from differential import run_differential_suite, run_fault_injection_checks  # noqa: E402


def main():
    if not __debug__:
        raise SystemExit("app_differential checks require assertions; Python -O is not permitted")

    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--cc", required=True)
    args = parser.parse_args()

    cases = 0

    # 1. Non-executable supplied compiler must reject fail-closed without mutating it
    with tempfile.TemporaryDirectory(prefix="l001-p09-diff-sentinel-") as folder:
        sentinel = Path(folder) / "not-exec"
        sentinel.write_bytes(b"preserve compiler bytes\n")
        sentinel.chmod(0o600)
        rejected = subprocess.run(
            ["bash", str(ROOT / "tests/app_differential.sh")],
            env={**os.environ, "L001_TEST_COMPILER": str(sentinel)},
            capture_output=True,
            timeout=15,
        )
        assert rejected.returncode != 0 and b"L001_CASES=" not in rejected.stdout
        assert b"supplied test compiler" in rejected.stderr
        assert sentinel.read_bytes() == b"preserve compiler bytes\n"
        cases += 1

    # 2. Run full held-out differential suite across L001 debug, L001 release, and Python reference
    report = run_differential_suite(args.compiler, args.cc)
    assert report["version"] == 1
    assert report["seed"] == 20261120
    assert len(report["appSourceHashes"]) >= 3
    assert len(report["binaryHashes"]) == 2
    assert len(report["inputHashes"]) == 10
    assert len(report["scenarios"]) == 7
    cases += 1

    for scenario in report["scenarios"]:
        assert scenario["debugVsRelease"]["exactStdoutMatch"] is True
        assert scenario["debugVsRelease"]["hostErrnoDifferences"] == []
        # On the same Linux host, L001 release and Python reference agree byte-for-byte too.
        assert scenario["releaseVsPython"]["exactStdoutMatch"] is True
        assert scenario["releaseVsPython"]["hostErrnoDifferences"] == []
        cases += 1

    # 3. Fault-injection checks prove wrong hash, missing end, bad exit status, etc. all reject
    fault_checks = run_fault_injection_checks()
    assert fault_checks >= 12
    cases += fault_checks

    assert cases > 0
    print(
        f"App differential: {len(report['scenarios'])} held-out scenarios (debug/release/python) "
        f"and {fault_checks} fault-injection checks passed"
    )
    print(f"L001_CASES={cases}")


if __name__ == "__main__":
    main()
