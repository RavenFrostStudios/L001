#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted standalone native deployment handoff checks (l001-p09-app-deployment)."""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
APP_CMP = ROOT / "benchmarks/app_comparison"
sys.path.insert(0, str(APP_CMP))

from deployment import (  # noqa: E402
    MANIFEST_NAME,
    DeploymentError,
    package_deployment,
    run_deployed_smoke,
    validate_deployment,
)


def main():
    if not __debug__:
        raise SystemExit("app_deployment checks require assertions; Python -O is not permitted")

    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--cc", required=True)
    args = parser.parse_args()

    cases = 0

    # 1. Reject non-executable supplied compiler fail-closed
    with tempfile.TemporaryDirectory(prefix="l001-p09-deploy-sentinel-") as folder:
        sentinel = Path(folder) / "not-exec"
        sentinel.write_bytes(b"keep bytes\n")
        sentinel.chmod(0o600)
        rejected = subprocess.run(
            ["bash", str(ROOT / "tests/app_deployment.sh")],
            env={**os.environ, "L001_TEST_COMPILER": str(sentinel)},
            capture_output=True,
            timeout=15,
        )
        assert rejected.returncode != 0 and b"L001_CASES=" not in rejected.stdout
        assert b"supplied test compiler" in rejected.stderr
        assert sentinel.read_bytes() == b"keep bytes\n"
        cases += 1

    with tempfile.TemporaryDirectory(prefix="l001-p09-deploy-root ") as tmp_str:
        tmp = Path(tmp_str)
        # Deployment directory deliberately contains spaces
        deploy_dir = tmp / "clean native deploy dir"
        manifest_path = package_deployment(args.compiler, args.cc, deploy_dir, profile="release")
        assert manifest_path.is_file()
        manifest = validate_deployment(deploy_dir)
        assert manifest["pythonInProductionPath"] is False
        assert manifest["runtimeDependencies"]["containsPythonRuntime"] is False
        assert len(manifest["sourceHashes"]) >= 3
        cases += 1

        # Execute deployed binary from clean directory with empty PATH (no Python)
        smoke_checks = run_deployed_smoke(deploy_dir)
        assert smoke_checks == 3
        cases += smoke_checks

        def must_reject(bundle_dir: Path, label: str):
            nonlocal cases
            try:
                validate_deployment(bundle_dir)
            except DeploymentError:
                cases += 1
            else:
                raise AssertionError(f"deployment validator unexpectedly accepted: {label}")

        # Negative 1: missing binary
        missing_bin_dir = tmp / "neg_missing_bin"
        shutil.copytree(deploy_dir, missing_bin_dir)
        (missing_bin_dir / "asset_audit").unlink()
        must_reject(missing_bin_dir, "missing binary")

        # Negative 2: corrupted/tampered binary bytes (same size)
        tampered_bin_dir = tmp / "neg_tampered_bin"
        shutil.copytree(deploy_dir, tampered_bin_dir)
        bin_file = tampered_bin_dir / "asset_audit"
        raw = bytearray(bin_file.read_bytes())
        raw[-1] ^= 0xFF
        bin_file.write_bytes(bytes(raw))
        must_reject(tampered_bin_dir, "tampered binary bytes")

        # Negative 3: missing dependency metadata
        bad_meta_dir = tmp / "neg_bad_meta"
        shutil.copytree(deploy_dir, bad_meta_dir)
        m = json.loads((bad_meta_dir / MANIFEST_NAME).read_text(encoding="utf-8"))
        m["runtimeDependencies"]["sharedLibraries"] = []
        (bad_meta_dir / MANIFEST_NAME).write_text(json.dumps(m), encoding="utf-8")
        must_reject(bad_meta_dir, "empty sharedLibraries metadata")

        # Negative 4: forbidden credential / Bell / Python file bundled
        for bad_name in (".env.local", "codexbell.phase-9.json", "helper.py", "extra_unlisted.txt"):
            contaminated_dir = tmp / f"neg_contam_{bad_name.replace('.', '_')}"
            shutil.copytree(deploy_dir, contaminated_dir)
            (contaminated_dir / bad_name).write_text("should not be here\n", encoding="utf-8")
            must_reject(contaminated_dir, f"contaminated bundle ({bad_name})")

        # Negative 5: missing manifest
        no_manifest_dir = tmp / "neg_no_manifest"
        shutil.copytree(deploy_dir, no_manifest_dir)
        (no_manifest_dir / MANIFEST_NAME).unlink()
        must_reject(no_manifest_dir, "missing manifest")

        # Negative 6: manifest claiming pythonInProductionPath=true
        py_claim_dir = tmp / "neg_py_claim"
        shutil.copytree(deploy_dir, py_claim_dir)
        m2 = json.loads((py_claim_dir / MANIFEST_NAME).read_text(encoding="utf-8"))
        m2["pythonInProductionPath"] = True
        (py_claim_dir / MANIFEST_NAME).write_text(json.dumps(m2), encoding="utf-8")
        must_reject(py_claim_dir, "pythonInProductionPath=true")

    assert cases > 0
    print(f"App deployment: clean no-Python native handoff and negative bundle checks passed")
    print(f"L001_CASES={cases}")


if __name__ == "__main__":
    main()
