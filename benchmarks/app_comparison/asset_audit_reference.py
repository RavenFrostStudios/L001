#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Standalone independent Python 3 reference CLI for examples/asset_audit.

Implements the frozen examples/asset_audit CLI contract:
- Every command-line argument is treated as a file path (no flags/options).
- Whole-file binary read into memory (O(n) temporary memory, read-only).
- RFC 9923 FNV-1a-64 (non-cryptographic) fingerprint rendered in unsigned decimal.
- UTF-8 TSV with LF line endings on stdout; zero-based argument index per row.
- Host-defined positive errno values on input read failure; never writes inputs.
- Exit 0 (all ok), 1 (one or more input errors), 2 (no arguments),
  101 (POSIX non-UTF-8 argument after header), 102 (stdout write failure).
"""

import os
import sys

FNV_OFFSET_BASIS_64 = 0xCBF29CE484222325
FNV_PRIME_64 = 0x00000100000001B3
MASK_64 = 0xFFFFFFFFFFFFFFFF


def compute_fnv1a_64(raw_bytes: bytes) -> int:
    """Compute unsigned 64-bit FNV-1a per RFC 9923 Sections 2 and 5."""
    acc = FNV_OFFSET_BASIS_64
    for byte in raw_bytes:
        acc ^= byte
        acc = (acc * FNV_PRIME_64) & MASK_64
    return acc


def _write_stdout_line(text: str) -> None:
    payload = (text + "\n").encode("utf-8")
    try:
        view = memoryview(payload)
        sent = 0
        while sent < len(payload):
            n = os.write(1, view[sent:])
            if n <= 0:
                raise OSError("short stdout write")
            sent += n
    except OSError:
        try:
            os.write(2, b"asset_audit_reference: console write failure\n")
        except OSError:
            pass
        sys.exit(102)


def _write_stderr_line(text: str) -> None:
    payload = (text + "\n").encode("utf-8")
    try:
        view = memoryview(payload)
        sent = 0
        while sent < len(payload):
            n = os.write(2, view[sent:])
            if n <= 0:
                break
            sent += n
    except OSError:
        pass


def _is_valid_utf8_arg(arg: str) -> bool:
    """Reject POSIX surrogate-escaped non-UTF-8 command-line bytes."""
    try:
        arg.encode("utf-8", errors="strict")
    except UnicodeEncodeError:
        return False
    return True


def _read_whole_file_readonly(path: str) -> bytes:
    """Read an ordinary file completely into memory without writing."""
    with open(path, "rb") as handle:
        return handle.read()


def run_cli(argv: list[str]) -> int:
    if len(argv) == 0:
        _write_stderr_line("usage: asset_audit FILE...")
        return 2

    _write_stdout_line("L001-ASSET-REPORT\t1")
    failures = 0

    for index, raw_arg in enumerate(argv):
        if os.name == "posix" and not _is_valid_utf8_arg(raw_arg):
            _write_stderr_line("asset_audit_reference: non-UTF-8 argument rejected")
            return 101
        if "\x00" in raw_arg:
            # Embedded NUL cannot be passed via POSIX execve argv, but guard in-process callers.
            _write_stdout_line(f"{index}\terror\t0\t22")
            failures += 1
            continue
        try:
            content = _read_whole_file_readonly(raw_arg)
        except OSError as exc:
            code = exc.errno if isinstance(exc.errno, int) and exc.errno > 0 else 1
            _write_stdout_line(f"{index}\terror\t0\t{code}")
            failures += 1
        else:
            digest = compute_fnv1a_64(content)
            _write_stdout_line(f"{index}\tok\t{len(content)}\t{digest}")

    _write_stdout_line(f"end\t{len(argv)}\t{failures}")
    return 1 if failures != 0 else 0


def main() -> None:
    sys.exit(run_cli(sys.argv[1:]))


if __name__ == "__main__":
    main()
