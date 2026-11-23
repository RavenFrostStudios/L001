#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Independent third-party TSV report parser and FNV-1a-64 oracle.

Validates asset_audit CLI output independently of both examples/asset_audit
and benchmarks/app_comparison/asset_audit_reference.py.
"""

from dataclasses import dataclass
import hashlib
import re
from typing import Optional

UINT_RE = re.compile(r"^(0|[1-9][0-9]*)$")
MAX_U64 = (1 << 64) - 1
ORACLE_OFFSET = 14695981039346656037
ORACLE_PRIME = 1099511628211


class ReportOracleError(ValueError):
    """Raised when an asset_audit report or comparison violates the contract."""


@dataclass(frozen=True)
class ReportRow:
    index: int
    kind: str  # "ok" or "error"
    byte_len: int
    value: int  # fnv1a64 when ok, positive host errno when error


@dataclass(frozen=True)
class ParsedReport:
    rows: tuple[ReportRow, ...]
    total_args: int
    failed_args: int


def oracle_fnv1a64(data: bytes) -> int:
    """Independent reference implementation of RFC 9923 FNV-1a-64."""
    state = ORACLE_OFFSET
    # Process via memoryview unsigned byte values to stay independent of reference CLI.
    view = memoryview(data)
    for idx in range(len(view)):
        state = ((state ^ view[idx]) * ORACLE_PRIME) % 18446744073709551616
    return state


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _parse_uint(token: str, field_name: str, *, allow_zero: bool = True, max_val: Optional[int] = None) -> int:
    if not UINT_RE.fullmatch(token):
        raise ReportOracleError(f"invalid unsigned integer for {field_name}: {token!r}")
    value = int(token)
    if not allow_zero and value <= 0:
        raise ReportOracleError(f"{field_name} must be positive, got {value}")
    if max_val is not None and value > max_val:
        raise ReportOracleError(f"{field_name} exceeds maximum {max_val}: {value}")
    return value


def parse_report_bytes(
    stdout_bytes: bytes,
    stderr_bytes: bytes,
    exit_status: int,
    expected_arg_count: int,
) -> Optional[ParsedReport]:
    """Strictly parse and validate a complete CLI execution outcome.

    Returns None when expected_arg_count == 0 and the usage/exit-2 contract holds.
    Raises ReportOracleError on any structural, encoding, line-ending, or status fault.
    """
    if expected_arg_count == 0:
        if exit_status != 2:
            raise ReportOracleError(f"expected exit status 2 for zero args, got {exit_status}")
        if stdout_bytes != b"":
            raise ReportOracleError(f"expected empty stdout for zero args, got {stdout_bytes!r}")
        if stderr_bytes != b"usage: asset_audit FILE...\n":
            raise ReportOracleError(f"unexpected zero-arg stderr: {stderr_bytes!r}")
        return None

    if stderr_bytes != b"":
        raise ReportOracleError(f"unexpected stderr on completed report: {stderr_bytes!r}")
    if b"\r" in stdout_bytes:
        raise ReportOracleError("report must use LF line endings only; CR byte found")
    if not stdout_bytes.endswith(b"\n"):
        raise ReportOracleError("report is truncated: missing trailing LF")

    try:
        text = stdout_bytes.decode("utf-8", errors="strict")
    except UnicodeDecodeError as exc:
        raise ReportOracleError(f"report is not valid UTF-8: {exc}") from exc

    lines = text.split("\n")[:-1]  # strip final empty string after trailing LF
    expected_lines = expected_arg_count + 2
    if len(lines) < 2:
        raise ReportOracleError(f"report too short: got {len(lines)} lines")
    if lines[0] != "L001-ASSET-REPORT\t1":
        raise ReportOracleError(f"invalid report header: {lines[0]!r}")
    if len(lines) != expected_lines:
        raise ReportOracleError(
            f"line count mismatch: expected {expected_lines} lines for {expected_arg_count} args, got {len(lines)}"
        )

    rows: list[ReportRow] = []
    counted_failures = 0
    for expected_index in range(expected_arg_count):
        line = lines[1 + expected_index]
        fields = line.split("\t")
        if len(fields) != 4:
            raise ReportOracleError(f"row {expected_index} must have 4 tab-separated fields, got {fields!r}")
        idx = _parse_uint(fields[0], "row index")
        if idx != expected_index:
            raise ReportOracleError(f"row index out of order: expected {expected_index}, got {idx}")
        kind = fields[1]
        if kind == "ok":
            byte_len = _parse_uint(fields[2], "byte_len", max_val=MAX_U64)
            digest = _parse_uint(fields[3], "fnv1a64", max_val=MAX_U64)
            rows.append(ReportRow(index=idx, kind="ok", byte_len=byte_len, value=digest))
        elif kind == "error":
            placeholder = _parse_uint(fields[2], "error placeholder length")
            if placeholder != 0:
                raise ReportOracleError(f"error row {idx} placeholder length must be 0, got {placeholder}")
            err_code = _parse_uint(fields[3], "host errno", allow_zero=False, max_val=MAX_U64)
            counted_failures += 1
            rows.append(ReportRow(index=idx, kind="error", byte_len=0, value=err_code))
        else:
            raise ReportOracleError(f"unknown row kind at index {idx}: {kind!r}")

    end_fields = lines[-1].split("\t")
    if len(end_fields) != 3 or end_fields[0] != "end":
        raise ReportOracleError(f"missing or malformed end summary row: {lines[-1]!r}")
    total = _parse_uint(end_fields[1], "summary total")
    failed = _parse_uint(end_fields[2], "summary failures")
    if total != expected_arg_count:
        raise ReportOracleError(f"summary total {total} != expected arg count {expected_arg_count}")
    if failed != counted_failures:
        raise ReportOracleError(f"summary failure count {failed} != error rows {counted_failures}")

    expected_exit = 1 if counted_failures > 0 else 0
    if exit_status != expected_exit:
        raise ReportOracleError(f"exit status {exit_status} != expected {expected_exit} (failures={counted_failures})")

    return ParsedReport(rows=tuple(rows), total_args=total, failed_args=failed)


def verify_against_expected_inputs(
    parsed: ParsedReport,
    expected_entries: list[dict],
) -> None:
    """Verify every parsed row against independently computed expected file bytes or error expectation."""
    if len(parsed.rows) != len(expected_entries):
        raise ReportOracleError(
            f"row count {len(parsed.rows)} != expected entries {len(expected_entries)}"
        )
    for row, spec in zip(parsed.rows, expected_entries):
        expect_kind = spec["kind"]
        if row.kind != expect_kind:
            raise ReportOracleError(
                f"row {row.index}: expected kind {expect_kind!r}, got {row.kind!r}"
            )
        if expect_kind == "ok":
            payload = spec["bytes"]
            expected_len = len(payload)
            expected_hash = oracle_fnv1a64(payload)
            if row.byte_len != expected_len:
                raise ReportOracleError(
                    f"row {row.index}: byte length {row.byte_len} != oracle {expected_len}"
                )
            if row.value != expected_hash:
                raise ReportOracleError(
                    f"row {row.index}: fingerprint {row.value} != oracle {expected_hash}"
                )
        elif expect_kind == "error":
            if row.byte_len != 0 or row.value <= 0:
                raise ReportOracleError(f"row {row.index}: invalid error row {row}")
            allowed = spec.get("expectedErrno")
            if allowed is not None and row.value != allowed:
                raise ReportOracleError(
                    f"row {row.index}: expected errno {allowed}, got {row.value}"
                )
        else:
            raise ReportOracleError(f"invalid oracle spec kind: {expect_kind!r}")


def compare_reports(
    label_a: str,
    stdout_a: bytes,
    status_a: int,
    parsed_a: Optional[ParsedReport],
    label_b: str,
    stdout_b: bytes,
    status_b: int,
    parsed_b: Optional[ParsedReport],
) -> dict:
    """Compare two validated runs; require exact agreement on valid rows and report errno notes."""
    if status_a != status_b:
        raise ReportOracleError(
            f"exit status mismatch between {label_a} ({status_a}) and {label_b} ({status_b})"
        )
    if parsed_a is None and parsed_b is None:
        if stdout_a != stdout_b:
            raise ReportOracleError(f"stdout mismatch for zero-arg run: {label_a} vs {label_b}")
        return {"exactStdoutMatch": True, "hostErrnoDifferences": []}
    if parsed_a is None or parsed_b is None:
        raise ReportOracleError(f"one run parsed as zero-arg and the other did not: {label_a} vs {label_b}")
    if parsed_a.total_args != parsed_b.total_args or parsed_a.failed_args != parsed_b.failed_args:
        raise ReportOracleError(f"summary mismatch between {label_a} and {label_b}")

    errno_diffs = []
    for row_a, row_b in zip(parsed_a.rows, parsed_b.rows):
        if row_a.index != row_b.index or row_a.kind != row_b.kind:
            raise ReportOracleError(
                f"row {row_a.index} kind mismatch: {label_a}={row_a.kind} vs {label_b}={row_b.kind}"
            )
        if row_a.kind == "ok":
            if row_a.byte_len != row_b.byte_len or row_a.value != row_b.value:
                raise ReportOracleError(
                    f"row {row_a.index} ok value mismatch: {label_a}={row_a} vs {label_b}={row_b}"
                )
        else:
            if row_a.value != row_b.value:
                errno_diffs.append({
                    "index": row_a.index,
                    label_a: row_a.value,
                    label_b: row_b.value,
                })

    exact_stdout = stdout_a == stdout_b
    if not errno_diffs and not exact_stdout:
        raise ReportOracleError(
            f"byte-level stdout mismatch without host errno difference: {label_a} vs {label_b}"
        )
    return {
        "exactStdoutMatch": exact_stdout,
        "hostErrnoDifferences": errno_diffs,
    }
