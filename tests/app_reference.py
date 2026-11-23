#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted checks for the standalone Python reference CLI (l001-p09-app-reference)."""

import errno
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
APP_CMP = ROOT / "benchmarks/app_comparison"
sys.path.insert(0, str(APP_CMP))

from report_oracle import (  # noqa: E402
    ReportOracleError,
    oracle_fnv1a64,
    parse_report_bytes,
    verify_against_expected_inputs,
)

CONTRACT_PATH = APP_CMP / "asset_audit_contract-v1.json"
REF_CLI = APP_CMP / "asset_audit_reference.py"


def run_ref(args, *, cwd=None, stdout=subprocess.PIPE, preexec_fn=None):
    return subprocess.run(
        [sys.executable, str(REF_CLI), *args],
        cwd=cwd,
        stdout=stdout,
        stderr=subprocess.PIPE,
        preexec_fn=preexec_fn,
        timeout=15,
    )


def main():
    if not __debug__:
        raise SystemExit("app_reference checks require assertions; Python -O is not permitted")

    cases = 0
    contract = json.loads(CONTRACT_PATH.read_text(encoding="utf-8"))
    assert contract["version"] == 1
    assert contract["application"] == "examples/asset_audit"
    assert contract["algorithm"]["cryptographic"] is False
    assert contract["hostErrorPortability"]["portableErrorTaxonomy"] is False
    assert contract["memoryModel"]["wholeFileBuffered"] is True
    assert contract["memoryModel"]["readOnlyInputs"] is True
    cases += 1

    with tempfile.TemporaryDirectory(prefix="l001-p09-ref-") as tmp_str:
        tmp = Path(tmp_str)

        # 1. Known vectors from contract checked against both Python reference CLI and independent oracle
        vector_paths = []
        vector_bytes = []
        for vec in contract["knownVectors"]:
            raw = bytes.fromhex(vec["hex"])
            assert len(raw) == vec["byteLen"]
            assert str(oracle_fnv1a64(raw)) == vec["fnv1a64"], vec["id"]
            fpath = tmp / f"{vec['id']}.bin"
            fpath.write_bytes(raw)
            proc = run_ref([str(fpath)])
            expected_stdout = (
                f"L001-ASSET-REPORT\t1\n0\tok\t{vec['byteLen']}\t{vec['fnv1a64']}\nend\t1\t0\n"
            ).encode("utf-8")
            assert proc.returncode == 0 and proc.stdout == expected_stdout and proc.stderr == b"", proc
            parsed = parse_report_bytes(proc.stdout, proc.stderr, proc.returncode, 1)
            verify_against_expected_inputs(parsed, [{"kind": "ok", "bytes": raw}])
            assert fpath.read_bytes() == raw
            vector_paths.append(fpath)
            vector_bytes.append(raw)
            cases += 1

        # 2. Zero-argument usage contract (exit 2, empty stdout, exact stderr)
        zero = run_ref([])
        parse_report_bytes(zero.stdout, zero.stderr, zero.returncode, 0)
        assert zero.returncode == 2 and zero.stdout == b"" and zero.stderr == b"usage: asset_audit FILE...\n"
        cases += 1

        # 3. Duplicate arguments preserve order and emit duplicate rows
        dup = run_ref([str(vector_paths[2]), str(vector_paths[0]), str(vector_paths[2])])
        dup_parsed = parse_report_bytes(dup.stdout, dup.stderr, dup.returncode, 3)
        verify_against_expected_inputs(
            dup_parsed,
            [
                {"kind": "ok", "bytes": vector_bytes[2]},
                {"kind": "ok", "bytes": vector_bytes[0]},
                {"kind": "ok", "bytes": vector_bytes[2]},
            ],
        )
        cases += 1

        # 4. Mixed missing file, empty path, directory, and valid file -> exit 1, continues after errors
        missing = tmp / "absent.bin"
        subdir = tmp / "a_directory"
        subdir.mkdir()
        mixed = run_ref([str(missing), str(vector_paths[1]), "", str(subdir), str(vector_paths[0])])
        mixed_parsed = parse_report_bytes(mixed.stdout, mixed.stderr, mixed.returncode, 5)
        verify_against_expected_inputs(
            mixed_parsed,
            [
                {"kind": "error", "expectedErrno": errno.ENOENT},
                {"kind": "ok", "bytes": vector_bytes[1]},
                {"kind": "error", "expectedErrno": errno.ENOENT},
                {"kind": "error"},
                {"kind": "ok", "bytes": vector_bytes[0]},
            ],
        )
        assert mixed.returncode == 1
        cases += 1

        # 5. Flag-like filenames and filenames with spaces/tabs/newlines/Unicode are treated as filenames
        dash_file = tmp / "-dash-not-flag.bin"
        dash_payload = b"dash filename bytes\x00\x01"
        dash_file.write_bytes(dash_payload)
        weird_file = tmp / "name \u03bb\twith\nnewline.bin"
        weird_payload = bytes(range(256))
        weird_file.write_bytes(weird_payload)
        rel = run_ref([dash_file.name, weird_file.name], cwd=tmp)
        rel_parsed = parse_report_bytes(rel.stdout, rel.stderr, rel.returncode, 2)
        verify_against_expected_inputs(
            rel_parsed,
            [{"kind": "ok", "bytes": dash_payload}, {"kind": "ok", "bytes": weird_payload}],
        )
        assert dash_file.read_bytes() == dash_payload and weird_file.read_bytes() == weird_payload
        cases += 1

        # 6. POSIX non-UTF-8 argument rejects with status 101 after header; closed stdout exits 102
        if os.name == "posix":
            bad_utf8 = run_ref([b"invalid-utf8-\xff.bin"])
            assert bad_utf8.returncode == 101
            assert bad_utf8.stdout == b"L001-ASSET-REPORT\t1\n"
            assert bad_utf8.stderr != b""
            cases += 1

            closed_out = run_ref([str(vector_paths[0])], stdout=None, preexec_fn=lambda: os.close(1))
            assert closed_out.returncode == 102 and b"console write failure" in closed_out.stderr
            cases += 1

        if Path("/dev/full").exists():
            with open("/dev/full", "wb", buffering=0) as full_dev:
                full_out = run_ref([str(vector_paths[0])], stdout=full_dev)
            assert full_out.returncode == 102 and b"console write failure" in full_out.stderr
            cases += 1

        # 7. Incomplete/malformed output must be rejected by independent report oracle
        for bad_label, bad_stdout, bad_stderr, bad_code, arg_n in (
            ("missing_end", b"L001-ASSET-REPORT\t1\n0\tok\t0\t14695981039346656037\n", b"", 0, 1),
            ("wrong_header", b"L001-ASSET-REPORT\t2\n0\tok\t0\t14695981039346656037\nend\t1\t0\n", b"", 0, 1),
            ("crlf_lines", b"L001-ASSET-REPORT\t1\r\n0\tok\t0\t14695981039346656037\r\nend\t1\t0\r\n", b"", 0, 1),
            ("summary_mismatch", b"L001-ASSET-REPORT\t1\n0\tok\t0\t14695981039346656037\nend\t1\t1\n", b"", 1, 1),
            ("unexpected_stderr", b"L001-ASSET-REPORT\t1\n0\tok\t0\t14695981039346656037\nend\t1\t0\n", b"warn\n", 0, 1),
            ("zero_arg_wrong_exit", b"", b"usage: asset_audit FILE...\n", 1, 0),
        ):
            try:
                parse_report_bytes(bad_stdout, bad_stderr, bad_code, arg_n)
            except ReportOracleError:
                cases += 1
            else:
                raise AssertionError(f"oracle unexpectedly accepted malformed report: {bad_label}")

    assert cases > 0
    print("App reference: frozen contract, RFC 9923 vectors, edge paths and oracle rejections passed")
    print(f"L001_CASES={cases}")


if __name__ == "__main__":
    main()
