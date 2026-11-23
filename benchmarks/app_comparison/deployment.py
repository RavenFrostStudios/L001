#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Standalone native deployment handoff packager and validator for examples/asset_audit.

Packages ONLY the compiled native binary and a versioned manifest into a clean
deployment directory, verifies zero Python runtime dependencies, executes the
deployed binary in a stripped environment with no Python on PATH, and rejects
missing, corrupted, or contaminated bundles.
"""

import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tempfile

from report_oracle import (
    ReportOracleError,
    parse_report_bytes,
    verify_against_expected_inputs,
)

ROOT = Path(__file__).resolve().parents[2]
APP_DIR = ROOT / "examples/asset_audit"
MANIFEST_NAME = "deployment-manifest-v1.json"
MANIFEST_SCHEMA = Path(__file__).resolve().parent / "schemas/app-deployment-manifest-v1.json"
FORBIDDEN_PREFIXES = ("codexbell", ".codexbell", ".env")
FORBIDDEN_SUFFIXES = (".py", ".pyc", ".key", ".pem")
PYTHON_LIB_RE = re.compile(r"libpython", re.IGNORECASE)


class DeploymentError(ValueError):
    """Raised when a native deployment bundle fails packaging or validation."""


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def inspect_shared_libraries(binary_path: Path) -> dict:
    """Inspect ordinary native runtime shared libraries via ldd (Linux/ELF)."""
    ldd_bin = shutil.which("ldd")
    if not ldd_bin:
        raise DeploymentError("ldd is required on Linux to inspect native shared library dependencies")
    proc = subprocess.run([ldd_bin, str(binary_path)], capture_output=True, text=True, timeout=15)
    if proc.returncode != 0:
        # Static executables on glibc ldd may return 1 with 'not a dynamic executable'.
        combined = proc.stdout + proc.stderr
        if "not a dynamic executable" in combined.lower() or "statically linked" in combined.lower():
            return {
                "inspectionMethod": "ldd",
                "sharedLibraries": ["statically-linked"],
                "containsPythonRuntime": False,
            }
        raise DeploymentError(f"ldd failed for {binary_path}: {combined}")

    libs = []
    for raw_line in proc.stdout.splitlines():
        line = raw_line.strip()
        if not line:
            continue
        if "not found" in line.lower():
            raise DeploymentError(f"unresolved shared library dependency: {line}")
        name = line.split("=>", 1)[0].strip().split()[0]
        if name:
            libs.append(name)
    if not libs:
        raise DeploymentError("ldd produced no dependency entries")
    has_python = any(PYTHON_LIB_RE.search(lib) for lib in libs)
    return {
        "inspectionMethod": "ldd",
        "sharedLibraries": sorted(set(libs)),
        "containsPythonRuntime": has_python,
    }


def _collect_source_hashes() -> dict[str, str]:
    hashes = {}
    for path in sorted(APP_DIR.rglob("*")):
        if path.is_file():
            hashes[path.relative_to(ROOT).as_posix()] = sha256_file(path)
    return hashes


def package_deployment(
    compiler: Path,
    cc: str,
    deploy_dir: Path,
    *,
    profile: str = "release",
) -> Path:
    """Build examples/asset_audit and copy ONLY the native binary + manifest into deploy_dir."""
    if profile not in ("debug", "release"):
        raise DeploymentError(f"unsupported profile: {profile}")
    deploy_dir.mkdir(parents=True, exist_ok=True)
    if any(deploy_dir.iterdir()):
        raise DeploymentError(f"deployment directory must start empty: {deploy_dir}")

    ver_proc = subprocess.run([str(compiler.resolve()), "version"], capture_output=True, text=True, timeout=15)
    if ver_proc.returncode != 0 or not ver_proc.stdout.strip():
        raise DeploymentError(f"compiler version probe failed: {ver_proc.stderr}")
    compiler_version = ver_proc.stdout.strip()

    with tempfile.TemporaryDirectory(prefix="l001-p09-deploy-build-") as build_str:
        build_tmp = Path(build_str)
        project_copy = build_tmp / "asset_audit"
        shutil.copytree(APP_DIR, project_copy)
        built_bin = build_tmp / "asset_audit_bin"
        cmd = [str(compiler.resolve()), "build", str(project_copy), "--cc", cc, "-o", str(built_bin)]
        if profile == "release":
            cmd.append("--release")
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        if proc.returncode != 0:
            raise DeploymentError(f"native build failed: {proc.stdout}\n{proc.stderr}")

        binary_name = "asset_audit"
        dest_bin = deploy_dir / binary_name
        shutil.copy2(built_bin, dest_bin)
        dest_bin.chmod(0o755)

    deps = inspect_shared_libraries(dest_bin)
    if deps["containsPythonRuntime"]:
        raise DeploymentError("deployed native binary unexpectedly depends on libpython")

    manifest = {
        "version": 1,
        "kind": "native-app-deployment-manifest",
        "application": "examples/asset_audit",
        "target": {
            "system": platform.system(),
            "machine": platform.machine(),
            "platform": platform.platform(),
        },
        "toolchain": {
            "compilerVersion": compiler_version,
            "compilerSha256": sha256_file(compiler),
            "cBackend": cc,
            "profile": profile,
        },
        "sourceHashes": _collect_source_hashes(),
        "artifact": {
            "filename": binary_name,
            "bytes": dest_bin.stat().st_size,
            "sha256": sha256_file(dest_bin),
        },
        "runtimeDependencies": deps,
        "pythonInProductionPath": False,
        "scopeLimits": [
            "Local Linux native handoff check only; does not imply Windows support, stable public ABI, model training, or Python-ecosystem parity.",
            "Python is used only in developmental test orchestration and never invoked by the deployed native binary.",
        ],
    }
    manifest_path = deploy_dir / MANIFEST_NAME
    manifest_path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return manifest_path


def validate_deployment(deploy_dir: Path) -> dict:
    """Strictly validate a deployment directory and its manifest; fail closed on any tampering."""
    manifest_path = deploy_dir / MANIFEST_NAME
    if not manifest_path.is_file():
        raise DeploymentError(f"missing deployment manifest: {manifest_path}")

    # Validate against versioned JSON schema using repo's stdlib schema validator.
    schema_proc = subprocess.run(
        [sys.executable, str(ROOT / "tests/validate_diagnostics.py"), str(MANIFEST_SCHEMA), str(manifest_path)],
        capture_output=True,
        text=True,
        timeout=15,
    )
    if schema_proc.returncode != 0:
        raise DeploymentError(f"manifest failed schema validation: {schema_proc.stderr}")

    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if not manifest.get("sourceHashes"):
        raise DeploymentError("manifest sourceHashes must not be empty")
    if not manifest.get("scopeLimits"):
        raise DeploymentError("manifest scopeLimits must not be empty")
    if manifest["pythonInProductionPath"] is not False:
        raise DeploymentError("pythonInProductionPath must be false")

    deps = manifest["runtimeDependencies"]
    if not deps["sharedLibraries"]:
        raise DeploymentError("runtimeDependencies.sharedLibraries must not be empty")
    if deps["containsPythonRuntime"] is not False or any(
        PYTHON_LIB_RE.search(lib) for lib in deps["sharedLibraries"]
    ):
        raise DeploymentError("deployment manifest references a Python runtime library")

    artifact = manifest["artifact"]
    filename = artifact["filename"]
    if "/" in filename or "\\" in filename or filename in (".", ".."):
        raise DeploymentError(f"invalid artifact filename: {filename!r}")
    binary_path = deploy_dir / filename
    if not binary_path.is_file() or binary_path.is_symlink():
        raise DeploymentError(f"deployed binary missing or symlink: {binary_path}")
    if not os.access(binary_path, os.X_OK):
        raise DeploymentError(f"deployed binary is not executable: {binary_path}")
    if binary_path.stat().st_size != artifact["bytes"]:
        raise DeploymentError("deployed binary byte size does not match manifest")
    if sha256_file(binary_path) != artifact["sha256"]:
        raise DeploymentError("deployed binary SHA-256 does not match manifest")

    # Verify clean bundle contents: only the declared binary and manifest; reject forbidden files.
    allowed = {MANIFEST_NAME, filename}
    for entry in sorted(deploy_dir.rglob("*")):
        rel = entry.relative_to(deploy_dir).as_posix()
        lower = entry.name.casefold()
        if lower.startswith(FORBIDDEN_PREFIXES) or lower.endswith(FORBIDDEN_SUFFIXES):
            raise DeploymentError(f"forbidden file found in deployment bundle: {rel}")
        if rel not in allowed:
            raise DeploymentError(f"unexpected extra file in deployment bundle: {rel}")

    # Re-verify live runtime dependencies of the deployed binary match manifest.
    live_deps = inspect_shared_libraries(binary_path)
    if live_deps != deps:
        raise DeploymentError("live shared library dependencies differ from manifest")

    return manifest


def run_deployed_smoke(deploy_dir: Path) -> int:
    """Execute the deployed native binary from deploy_dir with no Python on PATH."""
    manifest = validate_deployment(deploy_dir)
    binary = deploy_dir / manifest["artifact"]["filename"]

    # Minimal environment: empty PATH directory containing zero Python executables.
    with tempfile.TemporaryDirectory(prefix="l001-p09-empty-path-") as empty_path_str, \
         tempfile.TemporaryDirectory(prefix="l001-p09-deploy fixtures ") as fixture_str:
        clean_env = {"PATH": empty_path_str, "LC_ALL": "C"}
        fixtures = Path(fixture_str)
        file_a = fixtures / "asset with spaces.bin"
        file_b = fixtures / "empty file.bin"
        payload_a = b"standalone native execution without python\x00\xff"
        payload_b = b""
        file_a.write_bytes(payload_a)
        file_b.write_bytes(payload_b)
        missing = fixtures / "missing asset.bin"

        checks = 0
        # 1. Valid files (with spaces in both deployment dir and input paths)
        p1 = subprocess.run([str(binary), str(file_a), str(file_b)], cwd=deploy_dir, env=clean_env,
                            capture_output=True, timeout=15)
        r1 = parse_report_bytes(p1.stdout, p1.stderr, p1.returncode, 2)
        verify_against_expected_inputs(r1, [{"kind": "ok", "bytes": payload_a}, {"kind": "ok", "bytes": payload_b}])
        assert file_a.read_bytes() == payload_a and file_b.read_bytes() == payload_b
        checks += 1

        # 2. Mixed valid + missing file
        p2 = subprocess.run([str(binary), str(missing), str(file_a)], cwd=deploy_dir, env=clean_env,
                            capture_output=True, timeout=15)
        r2 = parse_report_bytes(p2.stdout, p2.stderr, p2.returncode, 2)
        verify_against_expected_inputs(r2, [{"kind": "error"}, {"kind": "ok", "bytes": payload_a}])
        checks += 1

        # 3. Zero-argument usage contract
        p3 = subprocess.run([str(binary)], cwd=deploy_dir, env=clean_env, capture_output=True, timeout=15)
        parse_report_bytes(p3.stdout, p3.stderr, p3.returncode, 0)
        checks += 1

        return checks
