#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Whole-CLI differential comparison between examples/asset_audit and the Python reference.

Builds examples/asset_audit under the selected C backend (debug and release),
runs both L001 binaries and asset_audit_reference.py on identical bytes and argv,
validates every outcome via the independent report_oracle, verifies input
immutability, and supports deterministic fault-injection verification.
"""

import errno
import hashlib
import json
import os
from pathlib import Path
import random
import shutil
import subprocess
import sys
import tempfile
from typing import Optional

from report_oracle import (
    ReportOracleError,
    compare_reports,
    parse_report_bytes,
    sha256_bytes,
    verify_against_expected_inputs,
)

ROOT = Path(__file__).resolve().parents[2]
APP_DIR = ROOT / "examples/asset_audit"
REFERENCE_CLI = Path(__file__).resolve().parent / "asset_audit_reference.py"
CORPUS_PATH = Path(__file__).resolve().parent / "differential_corpus-v1.json"


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def generate_payload(spec: dict, base_seed: int) -> bytes:
    gen = spec["generator"]
    if gen == "literal_hex":
        return bytes.fromhex(spec["hex"])
    if gen == "literal_utf8":
        return spec["text"].encode("utf-8")
    if gen == "all_bytes":
        return bytes(range(256)) * int(spec.get("repeat", 1))
    if gen == "seeded_random":
        rng = random.Random(base_seed + int(spec["salt"]))
        return bytes(rng.randrange(256) for _ in range(int(spec["length"])))
    raise ValueError(f"unknown corpus generator: {gen}")


def materialize_corpus(corpus: dict, target_dir: Path) -> tuple[dict[str, Path], dict[str, bytes]]:
    file_paths: dict[str, Path] = {}
    file_bytes: dict[str, bytes] = {}
    base_seed = int(corpus["seed"])
    for entry in corpus["files"]:
        fid = entry["id"]
        payload = generate_payload(entry, base_seed)
        path = target_dir / entry["filename"]
        path.write_bytes(payload)
        file_paths[fid] = path
        file_bytes[fid] = payload
    return file_paths, file_bytes


def resolve_scenario_args(
    scenario: dict,
    work_dir: Path,
    file_paths: dict[str, Path],
    file_bytes: dict[str, bytes],
) -> tuple[list[str], list[dict], Optional[Path]]:
    use_rel = bool(scenario.get("useRelativeCwd", False))
    argv: list[str] = []
    expected: list[dict] = []
    for item in scenario["args"]:
        kind = item["type"]
        if kind == "file":
            fid = item["id"]
            path = file_paths[fid]
            argv.append(path.name if use_rel else str(path))
            expected.append({"kind": "ok", "bytes": file_bytes[fid]})
        elif kind == "missing":
            missing_path = work_dir / item["name"]
            if missing_path.exists():
                raise RuntimeError(f"missing fixture unexpectedly exists: {missing_path}")
            argv.append(missing_path.name if use_rel else str(missing_path))
            expected.append({"kind": "error", "expectedErrno": errno.ENOENT})
        elif kind == "directory":
            dir_path = work_dir / item["name"]
            dir_path.mkdir(exist_ok=True)
            argv.append(dir_path.name if use_rel else str(dir_path))
            expected.append({"kind": "error"})
        elif kind == "empty_path":
            argv.append("")
            expected.append({"kind": "error", "expectedErrno": errno.ENOENT})
        else:
            raise ValueError(f"unknown scenario arg type: {kind}")
    return argv, expected, (work_dir if use_rel else None)


def build_asset_audit(compiler: Path, cc: str, project_copy: Path, output_path: Path, release: bool) -> dict:
    cmd = [str(compiler.resolve()), "build", str(project_copy), "--cc", cc, "-o", str(output_path)]
    if release:
        cmd.append("--release")
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    if proc.returncode != 0:
        raise RuntimeError(f"failed to build asset_audit (release={release}): {proc.stdout}\n{proc.stderr}")
    return {
        "profile": "release" if release else "debug",
        "command": cmd,
        "binaryPath": str(output_path),
        "binarySha256": sha256_file(output_path),
    }


def _collect_app_source_hashes() -> dict[str, str]:
    result = {}
    for path in sorted(APP_DIR.rglob("*")):
        if path.is_file():
            result[path.relative_to(ROOT).as_posix()] = sha256_file(path)
    return result


def run_differential_suite(compiler: Path, cc: str, corpus_path: Path = CORPUS_PATH) -> dict:
    corpus = json.loads(corpus_path.read_text(encoding="utf-8"))
    with tempfile.TemporaryDirectory(prefix="l001-p09-diff-") as tmp_str:
        tmp = Path(tmp_str)
        project_copy = tmp / "asset_audit_project"
        shutil.copytree(APP_DIR, project_copy)

        builds = {
            "l001_debug": build_asset_audit(compiler, cc, project_copy, tmp / "asset_audit_debug", release=False),
            "l001_release": build_asset_audit(compiler, cc, project_copy, tmp / "asset_audit_release", release=True),
        }

        corpus_dir = tmp / "corpus"
        corpus_dir.mkdir()
        file_paths, file_bytes = materialize_corpus(corpus, corpus_dir)
        input_hashes_before = {fid: sha256_bytes(data) for fid, data in file_bytes.items()}

        runners = {
            "l001_debug": [builds["l001_debug"]["binaryPath"]],
            "l001_release": [builds["l001_release"]["binaryPath"]],
            "python_ref": [sys.executable, str(REFERENCE_CLI)],
        }

        scenario_reports = []
        for scenario in corpus["scenarios"]:
            argv, expected_entries, cwd = resolve_scenario_args(scenario, corpus_dir, file_paths, file_bytes)
            outcomes = {}
            for name, prefix in runners.items():
                full_cmd = prefix + argv
                proc = subprocess.run(full_cmd, cwd=cwd, capture_output=True, timeout=30)
                parsed = parse_report_bytes(proc.stdout, proc.stderr, proc.returncode, len(argv))
                if parsed is not None:
                    verify_against_expected_inputs(parsed, expected_entries)
                outcomes[name] = {
                    "argv": full_cmd,
                    "exitStatus": proc.returncode,
                    "stdoutSha256": sha256_bytes(proc.stdout),
                    "stderrSha256": sha256_bytes(proc.stderr),
                    "stdout": proc.stdout,
                    "parsed": parsed,
                }
                # Verify all input files remain byte-identical after every execution.
                for fid, path in file_paths.items():
                    if path.read_bytes() != file_bytes[fid]:
                        raise ReportOracleError(f"runner {name} mutated input file {fid}")

            cmp_debug_release = compare_reports(
                "l001_debug", outcomes["l001_debug"]["stdout"], outcomes["l001_debug"]["exitStatus"],
                outcomes["l001_debug"]["parsed"],
                "l001_release", outcomes["l001_release"]["stdout"], outcomes["l001_release"]["exitStatus"],
                outcomes["l001_release"]["parsed"],
            )
            cmp_release_py = compare_reports(
                "l001_release", outcomes["l001_release"]["stdout"], outcomes["l001_release"]["exitStatus"],
                outcomes["l001_release"]["parsed"],
                "python_ref", outcomes["python_ref"]["stdout"], outcomes["python_ref"]["exitStatus"],
                outcomes["python_ref"]["parsed"],
            )
            scenario_reports.append({
                "id": scenario["id"],
                "argCount": len(argv),
                "argv": argv,
                "exitStatus": outcomes["l001_release"]["exitStatus"],
                "stdoutSha256": {k: v["stdoutSha256"] for k, v in outcomes.items()},
                "debugVsRelease": cmp_debug_release,
                "releaseVsPython": cmp_release_py,
            })

        return {
            "version": 1,
            "kind": "asset-audit-differential-report",
            "seed": corpus["seed"],
            "corpusPath": corpus_path.relative_to(ROOT).as_posix() if corpus_path.is_relative_to(ROOT) else str(corpus_path),
            "corpusSha256": sha256_file(corpus_path),
            "compilerSha256": sha256_file(compiler),
            "cc": cc,
            "referenceCliSha256": sha256_file(REFERENCE_CLI),
            "appSourceHashes": _collect_app_source_hashes(),
            "binaryHashes": {k: v["binarySha256"] for k, v in builds.items()},
            "inputHashes": input_hashes_before,
            "scenarios": scenario_reports,
            "scope": "Local held-out differential correctness only; no timing advantage or cross-platform claim.",
        }


def run_fault_injection_checks() -> int:
    """Prove the oracle and comparator fail closed on injected defects."""
    from report_oracle import oracle_fnv1a64

    sample_bytes = b"fault-injection-payload"
    good_hash = oracle_fnv1a64(sample_bytes)
    valid_stdout = f"L001-ASSET-REPORT\t1\n0\tok\t{len(sample_bytes)}\t{good_hash}\nend\t1\t0\n".encode("utf-8")
    valid_parsed = parse_report_bytes(valid_stdout, b"", 0, 1)
    expected = [{"kind": "ok", "bytes": sample_bytes}]
    verify_against_expected_inputs(valid_parsed, expected)

    checks = 0

    def must_reject(fn, label):
        nonlocal checks
        try:
            fn()
        except ReportOracleError:
            checks += 1
        else:
            raise AssertionError(f"fault injection was unexpectedly accepted: {label}")

    # 1. Wrong fingerprint value
    bad_hash_stdout = f"L001-ASSET-REPORT\t1\n0\tok\t{len(sample_bytes)}\t{good_hash ^ 1}\nend\t1\t0\n".encode("utf-8")
    bad_hash_parsed = parse_report_bytes(bad_hash_stdout, b"", 0, 1)
    must_reject(lambda: verify_against_expected_inputs(bad_hash_parsed, expected), "wrong fingerprint vs oracle")
    must_reject(
        lambda: compare_reports("good", valid_stdout, 0, valid_parsed, "bad", bad_hash_stdout, 0, bad_hash_parsed),
        "wrong fingerprint comparator",
    )

    # 2. Missing end record (truncated report)
    truncated = f"L001-ASSET-REPORT\t1\n0\tok\t{len(sample_bytes)}\t{good_hash}\n".encode("utf-8")
    must_reject(lambda: parse_report_bytes(truncated, b"", 0, 1), "missing end record")

    # 3. Missing trailing LF
    no_lf = valid_stdout[:-1]
    must_reject(lambda: parse_report_bytes(no_lf, b"", 0, 1), "missing trailing LF")

    # 4. CRLF line endings
    crlf = valid_stdout.replace(b"\n", b"\r\n")
    must_reject(lambda: parse_report_bytes(crlf, b"", 0, 1), "CRLF line endings")

    # 5. Wrong exit status (reports 0 errors but exits 1, or reports 1 error but exits 0)
    must_reject(lambda: parse_report_bytes(valid_stdout, b"", 1, 1), "wrong exit status 1 on all-ok")
    err_stdout = b"L001-ASSET-REPORT\t1\n0\terror\t0\t2\nend\t1\t1\n"
    must_reject(lambda: parse_report_bytes(err_stdout, b"", 0, 1), "wrong exit status 0 on error")

    # 6. Comparator exit status mismatch
    err_parsed = parse_report_bytes(err_stdout, b"", 1, 1)
    must_reject(
        lambda: compare_reports("ok", valid_stdout, 0, valid_parsed, "err", err_stdout, 1, err_parsed),
        "comparator status mismatch",
    )

    # 7. Swapped row order
    other_bytes = b"second-payload"
    swapped_stdout = (
        f"L001-ASSET-REPORT\t1\n"
        f"0\tok\t{len(other_bytes)}\t{oracle_fnv1a64(other_bytes)}\n"
        f"1\tok\t{len(sample_bytes)}\t{good_hash}\n"
        f"end\t2\t0\n"
    ).encode("utf-8")
    swapped_parsed = parse_report_bytes(swapped_stdout, b"", 0, 2)
    must_reject(
        lambda: verify_against_expected_inputs(
            swapped_parsed, [{"kind": "ok", "bytes": sample_bytes}, {"kind": "ok", "bytes": other_bytes}]
        ),
        "swapped argument order",
    )

    # 8. Out-of-order index column
    bad_idx = f"L001-ASSET-REPORT\t1\n1\tok\t{len(sample_bytes)}\t{good_hash}\nend\t1\t0\n".encode("utf-8")
    must_reject(lambda: parse_report_bytes(bad_idx, b"", 0, 1), "out of order row index")

    # 9. Nonzero placeholder length in error row
    bad_err_len = b"L001-ASSET-REPORT\t1\n0\terror\t5\t2\nend\t1\t1\n"
    must_reject(lambda: parse_report_bytes(bad_err_len, b"", 1, 1), "nonzero error placeholder length")

    # 10. Zero error code in error row
    zero_errno = b"L001-ASSET-REPORT\t1\n0\terror\t0\t0\nend\t1\t1\n"
    must_reject(lambda: parse_report_bytes(zero_errno, b"", 1, 1), "zero errno code")

    return checks
