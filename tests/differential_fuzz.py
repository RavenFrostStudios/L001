#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Bounded differential and malformed-source probes for the local GCC path."""

import argparse
import json
import os
import random
import re
import subprocess
import sys
import time
from dataclasses import dataclass
from fractions import Fraction
from pathlib import Path


WIDTHS = {"I8": 8, "I16": 16, "I32": 32, "I64": 64,
          "U8": 8, "U16": 16, "U32": 32, "U64": 64, "USize": 64}
SEEDS = (104729, 65537, 20260927, 314159, 271828, 8675309)
MALFORMED_SEEDS = (0xA47, 0xBEEF)
INVALID_PREFIX = b"module fuzz;\nfn main( -> I32 { return 0; }\n"
MAX_SOURCE_BYTES = 2048
MAX_ERRORS = 20
MAX_OUTPUT_BYTES = 65536
CHECK_TIMEOUT = 3
BUILD_TIMEOUT = 12
RUN_TIMEOUT = 2
MINIMIZE_ATTEMPTS = 8


@dataclass(frozen=True)
class Case:
    name: str
    type_name: str
    operation: str
    left: int
    right: int


class TimeoutFailure(Exception):
    pass


def bounds(type_name):
    width = WIDTHS[type_name]
    if type_name.startswith("I"):
        return -(1 << (width - 1)), (1 << (width - 1)) - 1
    return 0, (1 << width) - 1


def checked_oracle(case):
    """Python integers are unbounded; no C++ signed arithmetic is used."""
    low, high = bounds(case.type_name)
    assert low <= case.left <= high and low <= case.right <= high
    a, b, op = case.left, case.right, case.operation
    width = WIDTHS[case.type_name]
    if op == "add":
        value = a + b
    elif op == "sub":
        value = a - b
    elif op == "mul":
        value = a * b
    elif op in ("div", "mod"):
        if b == 0 or (a == low and b == -1 and low < 0):
            return "trap"
        quotient = (abs(a) // abs(b)) * (-1 if (a < 0) != (b < 0) else 1)
        value = quotient if op == "div" else a - quotient * b
    elif op == "neg":
        value = -a
    elif op == "shl":
        if b >= width:
            return "trap"
        value = (a << b) & ((1 << width) - 1)
    elif op == "shr":
        if b >= width:
            return "trap"
        value = a >> b
    elif op == "bit_and":
        value = a & b
    elif op == "bit_or":
        value = a | b
    elif op == "cmp_lt":
        return "1\n" if a < b else "0\n"
    elif op in ("wrap_add", "wrap_sub", "wrap_mul"):
        raw = {"wrap_add": a + b, "wrap_sub": a - b,
               "wrap_mul": a * b}[op] & ((1 << width) - 1)
        value = raw - (1 << width) if low < 0 and raw >= (1 << (width - 1)) else raw
    else:
        raise ValueError(f"unknown operation {op}")
    return "trap" if not low <= value <= high else f"{value}\n"


def oracle_selftests():
    cases = [
        (Case("min_div", "I64", "div", -(1 << 63), -1), "trap"),
        (Case("min_mod", "I64", "mod", -(1 << 63), -1), "trap"),
        (Case("negative_div", "I64", "div", -7, 3), "-2\n"),
        (Case("negative_mod", "I64", "mod", -7, 3), "-1\n"),
        (Case("u64_overflow", "U64", "add", (1 << 64) - 1, 1), "trap"),
        (Case("u64_wrap", "U64", "wrap_add", (1 << 64) - 1, 1), "0\n"),
        (Case("u8_shift", "U8", "shl", 255, 1), "254\n"),
        (Case("u8_shift_bad", "U8", "shl", 1, 8), "trap"),
        (Case("u8_underflow", "U8", "sub", 0, 1), "trap"),
    ]
    for case, expected in cases:
        assert checked_oracle(case) == expected, case
    assert Fraction(3, 2) * Fraction(1, 2) == Fraction(3, 4)
    return len(cases) + 1


def fixed_cases():
    return [
        Case("i64_negative_div", "I64", "div", -7, 3),
        Case("i64_negative_mod", "I64", "mod", -7, 3),
        Case("i8_add_overflow", "I8", "add", 127, 1),
        Case("i8_mul_overflow", "I8", "mul", -128, -1),
        Case("i16_sub_overflow", "I16", "sub", -32768, 1),
        Case("i32_div_zero", "I32", "div", 100, 0),
        Case("i32_min_div", "I32", "div", -(1 << 31), -1),
        Case("i64_min_mod", "I64", "mod", -(1 << 63), -1),
        Case("u8_underflow", "U8", "sub", 0, 1),
        Case("u8_shl_modulo", "U8", "shl", 255, 1),
        Case("u8_shift_bad", "U8", "shl", 1, 8),
        Case("u16_add_overflow", "U16", "add", 65535, 1),
        Case("u32_wrap", "U32", "wrap_add", (1 << 32) - 1, 1),
        Case("u64_wrap_mul", "U64", "wrap_mul", (1 << 64) - 1, 2),
        Case("u64_add_overflow", "U64", "add", (1 << 64) - 1, 1),
        Case("usize_less", "USize", "cmp_lt", 7, 9),
        Case("i32_less", "I32", "cmp_lt", -4, 3),
    ]


def seeded_cases():
    types = tuple(WIDTHS)
    for seed in SEEDS:
        rng = random.Random(seed)
        for index in range(2):
            type_name = rng.choice(types)
            low, high = bounds(type_name)
            operations = ["add", "sub", "mul", "div", "mod", "wrap_add",
                          "wrap_sub", "wrap_mul", "cmp_lt", "neg"]
            if low == 0:
                operations += ["shl", "shr", "bit_and", "bit_or"]
            op = rng.choice(operations)
            candidates = (low, high, 0, 1, 2, 7, 17)
            left = rng.choice([x for x in candidates if low <= x <= high] +
                              [rng.randint(low, high)])
            right = rng.choice([x for x in candidates if low <= x <= high] +
                               [rng.randint(low, high)])
            yield Case(f"seed_{seed}_{index}", type_name, op, left, right)


def source_for(case):
    op = case.operation
    a, b, type_name = case.left, case.right, case.type_name
    if op == "cmp_lt":
        expression = "left < right"
        body = ("let result_value: Bool = compare(a, b);\n"
                "    if result_value { std.console.print_i64(1); }\n"
                "    else { std.console.print_i64(0); }")
        result_type = "Bool"
        function_name = "compare"
    else:
        expressions = {"add": "left + right", "sub": "left - right",
                       "mul": "left * right", "div": "left / right",
                       "mod": "left % right", "neg": "-left",
                       "shl": "left << right", "shr": "left >> right",
                       "bit_and": "left & right", "bit_or": "left | right",
                       "wrap_add": "std.num.wrapping_add(left, right)",
                       "wrap_sub": "std.num.wrapping_sub(left, right)",
                       "wrap_mul": "std.num.wrapping_mul(left, right)"}
        expression = expressions[op]
        body = (f"let result_value: {type_name} = compute(a, b);\n"
                f"    let rendered = std.num.format_{type_name.lower()}(result_value);\n"
                "    std.console.print_text(&rendered);")
        result_type = type_name
        function_name = "compute"
    source = f"""module differential;
import std.num;
import std.console;
// deterministic case: {case.name}
fn {function_name}(left: {type_name}, right: {type_name}) -> {result_type} {{
    return {expression};
}}
fn main() -> I32 !{{io}} {{
    let sentinel: I32 = 0;
    let a: {type_name} = {a};
    let b: {type_name} = {b};
    {body}
    return 0;
}}
"""
    encoded = source.encode()
    assert len(encoded) <= MAX_SOURCE_BYTES, case.name
    return encoded


def float_cases():
    return (("F32", "+", Fraction(1, 2), Fraction(1, 4)),
            ("F64", "*", Fraction(3, 2), Fraction(1, 2)))


def float_source(type_name, op, left, right):
    def decimal(value):
        return str(float(value))
    expected = {"+": left + right, "*": left * right}[op]
    source = f"""module differential;
import std.console;
// deterministic floating case
fn main() -> I32 !{{io}} {{
    let sentinel: I32 = 0;
    let a: {type_name} = {decimal(left)};
    let b: {type_name} = {decimal(right)};
    let value: {type_name} = a {op} b;
    if value == {decimal(expected)} {{ std.console.print_i64(1); }}
    else {{ std.console.print_i64(0); }}
    return 0;
}}
"""
    return source.encode(), "1\n"


def invoke(argv, timeout, cwd=None):
    try:
        process = subprocess.run(argv, cwd=cwd, stdout=subprocess.PIPE,
                                 stderr=subprocess.PIPE, timeout=timeout, check=False)
    except subprocess.TimeoutExpired as error:
        raise TimeoutFailure(" ".join(map(str, argv))) from error
    if len(process.stdout) > MAX_OUTPUT_BYTES or len(process.stderr) > MAX_OUTPUT_BYTES:
        raise ValueError("child output exceeded byte limit")
    return process


def stage_project(work, source):
    project = work / "project"
    (project / "src").mkdir(parents=True, exist_ok=True)
    (project / "src/main.l001").write_bytes(source)
    (project / "l001.toml").write_text(
        '[project]\nname = "differential"\nlanguage = "0.1"\nentry = "src/main.l001"\n'
    )
    return project


def run_profiles(compiler, work, source, expected):
    project = stage_project(work, source)
    observations = []
    for profile in ("debug", "release"):
        binary = work / f"program-{profile}"
        command = [str(compiler), "build", str(project), "-o", str(binary),
                   "--cc", os.environ.get("L001_TEST_CC", "gcc")]
        if profile == "release":
            command.append("--release")
        built = invoke(command, BUILD_TIMEOUT)
        if built.returncode != 0:
            return "build_failure", {"profile": profile, "status": built.returncode,
                                     "stderr": built.stderr.decode(errors="replace")[:2048]}
        ran = invoke([str(binary)], RUN_TIMEOUT)
        observations.append((ran.returncode, ran.stdout, ran.stderr))
    normalized = [(status, out, err) for status, out, err in observations]
    if normalized[0] != normalized[1]:
        return "profile_mismatch", {"observations": describe(observations)}
    for status, out, err in observations:
        if expected == "trap":
            if status != 101 or out or not re.search(rb"L001 runtime trap at source line [1-9]", err):
                return "oracle_mismatch", {"expected": "trap", "observations": describe(observations)}
        elif status != 0 or out != expected.encode() or err:
            return "oracle_mismatch", {"expected": expected, "observations": describe(observations)}
    return None, {"observations": describe(observations)}


def observe_profiles(compiler, work, source, expected):
    try:
        return run_profiles(compiler, work, source, expected)
    except TimeoutFailure as error:
        return "timeout", {"command": str(error)}
    except ValueError as error:
        return "output_limit", {"message": str(error)}
    except OSError as error:
        return "artifact_or_tool_missing", {"message": str(error)}


def describe(observations):
    return [{"status": status, "stdout": out.decode(errors="replace")[:512],
             "stderr": err.decode(errors="replace")[:512]}
            for status, out, err in observations]


def malformed_payload(seed, index):
    rng = random.Random(seed * 100 + index)
    alphabet = b"{}[]()<>=;:+-*/%!?&|_^\\\"abcdefghijklmnopqrstuvwxyz0123456789\n\x00\xff\xc3"
    size = rng.randrange(16, 200)
    return bytes(rng.choice(alphabet) for _ in range(size))


def check_malformed(compiler, work, payload, inject=False):
    source = INVALID_PREFIX + payload
    if len(source) > MAX_SOURCE_BYTES:
        return "size_limit", {"bytes": len(source)}
    path = work / "malformed.l001"
    path.write_bytes(source)
    process = invoke([str(compiler), "check", str(path), "--diagnostics", "json"],
                     CHECK_TIMEOUT)
    status, output = process.returncode, process.stdout
    if inject:
        status, output = 0, b'{"schema_version":1,"status":0,"diagnostics":[]}'
    try:
        report = json.loads(output)
    except (UnicodeDecodeError, json.JSONDecodeError):
        return "invalid_json", {"status": status, "output": output[:512].decode(errors="replace")}
    if not isinstance(report, dict):
        return "invalid_json_shape", {"report": report}
    diagnostics = report.get("diagnostics")
    if status != 1 or report.get("status") != 1 or not isinstance(diagnostics, list):
        return "unexpected_accept", {"status": status, "report": report}
    if not 1 <= len(diagnostics) <= MAX_ERRORS:
        return "error_count", {"count": len(diagnostics)}
    for item in diagnostics:
        if not isinstance(item, dict):
            return "invalid_json_shape", {"diagnostic": item}
        span = item.get("span")
        if (item.get("category") != "source" or not isinstance(span, dict) or
                not isinstance(span.get("start"), int) or
                not isinstance(span.get("end"), int) or
                not 0 <= span["start"] <= span["end"] <= len(source)):
            return "invalid_span", {"diagnostic": item}
    return None, {"errors": len(diagnostics)}


def observe_malformed(compiler, work, payload, inject=False):
    try:
        return check_malformed(compiler, work, payload, inject)
    except TimeoutFailure as error:
        return "timeout", {"command": str(error)}
    except ValueError as error:
        return "output_limit", {"message": str(error)}
    except OSError as error:
        return "artifact_or_tool_missing", {"message": str(error)}


def minimize_oracle(compiler, work, source, expected, kind):
    attempts = 0
    current = source
    for removable in (b"// deterministic case: ", b"    let sentinel: I32 = 0;\n"):
        if attempts >= MINIMIZE_ATTEMPTS:
            break
        lines = current.splitlines(keepends=True)
        for line in lines:
            if removable not in line:
                continue
            candidate = current.replace(line, b"", 1)
            attempts += 1
            observed, _ = observe_profiles(compiler, work, candidate, expected)
            if observed == kind:
                current = candidate
            break
    return current, attempts


def minimize_malformed(compiler, work, payload, kind, inject):
    current = payload
    attempts = 0
    chunk = max(1, len(current) // 2)
    while current and attempts < MINIMIZE_ATTEMPTS:
        candidate = current[chunk:]
        attempts += 1
        observed, _ = observe_malformed(compiler, work, candidate, inject)
        if observed == kind:
            current = candidate
        else:
            chunk //= 2
            if chunk == 0:
                break
    return INVALID_PREFIX + current, attempts


def retain_failure(directory, name, kind, original, minimized, details, injection, attempts):
    directory.mkdir(parents=True, exist_ok=True)
    stem = re.sub(r"[^A-Za-z0-9_-]", "_", name)
    for suffix in range(1000):
        base = directory / (stem if suffix == 0 else f"{stem}_{suffix}")
        minimized_path = base.with_suffix(".l001")
        original_path = base.with_suffix(".original.l001")
        metadata_path = base.with_suffix(".json")
        if any(path.exists() for path in (minimized_path, original_path, metadata_path)):
            continue
        try:
            with minimized_path.open("xb") as stream:
                stream.write(minimized)
        except FileExistsError:
            continue
        with original_path.open("xb") as stream:
            stream.write(original)
        with metadata_path.open("x") as stream:
            stream.write(json.dumps({
                "kind": kind, "injection": injection, "original_bytes": len(original),
                "minimized_bytes": len(minimized), "minimization_attempts": attempts,
                "details": details, "limits": {
                    "source_bytes": MAX_SOURCE_BYTES, "diagnostics": MAX_ERRORS,
                    "output_bytes": MAX_OUTPUT_BYTES, "check_seconds": CHECK_TIMEOUT,
                    "build_seconds": BUILD_TIMEOUT, "run_seconds": RUN_TIMEOUT,
                },
            }, indent=2) + "\n")
        return minimized_path
    raise RuntimeError("failure directory contains too many same-name artifacts")


def run_smoke(args):
    started = time.monotonic()
    oracle_cases = oracle_selftests()
    generated = fixed_cases() + list(seeded_cases())
    for case in generated:
        source = source_for(case)
        expected = checked_oracle(case)
        kind, details = observe_profiles(args.compiler, args.work, source, expected)
        if kind:
            if kind == "timeout":
                print("TIMEOUTS=1")
            minimized, attempts = minimize_oracle(args.compiler, args.work, source, expected, kind)
            path = retain_failure(args.failure_dir, case.name, kind, source,
                                  minimized, details, None, attempts)
            raise RuntimeError(f"{case.name}: {kind}; retained {path}")
    for type_name, op, left, right in float_cases():
        source, expected = float_source(type_name, op, left, right)
        kind, details = observe_profiles(args.compiler, args.work, source, expected)
        if kind:
            if kind == "timeout":
                print("TIMEOUTS=1")
            minimized, attempts = minimize_oracle(args.compiler, args.work,
                                                   source, expected, kind)
            path = retain_failure(args.failure_dir, f"{type_name}_{op}", kind,
                                  source, minimized, details, None, attempts)
            raise RuntimeError(f"{type_name} {op}: {kind}; retained {path}")
    malformed = 0
    max_observed_errors = 0
    timeouts = 0
    for seed in MALFORMED_SEEDS:
        for index in range(12):
            payload = malformed_payload(seed, index)
            kind, details = observe_malformed(args.compiler, args.work, payload)
            if kind:
                if kind == "timeout":
                    timeouts += 1
                    print(f"TIMEOUTS={timeouts}")
                minimized, attempts = minimize_malformed(args.compiler, args.work,
                                                           payload, kind, False)
                path = retain_failure(args.failure_dir, f"malformed_{seed}_{index}",
                                      kind, INVALID_PREFIX + payload, minimized,
                                      details, None, attempts)
                raise RuntimeError(f"malformed seed {seed}/{index}: {kind}; retained {path}")
            max_observed_errors = max(max_observed_errors, details["errors"])
            malformed += 1
    cases = oracle_cases + 2 * (len(generated) + len(float_cases())) + malformed
    print("DIFFERENTIAL_SEEDS=" + ",".join(map(str, SEEDS)))
    print("MALFORMED_SEEDS=" + ",".join(map(str, MALFORMED_SEEDS)))
    print(f"DIFFERENTIAL_CASES={2 * (len(generated) + len(float_cases()))}")
    print(f"MALFORMED_CASES={malformed}")
    print(f"MAX_OBSERVED_ERRORS={max_observed_errors}")
    print(f"TIMEOUTS={timeouts}")
    print(f"ELAPSED_MS={int((time.monotonic() - started) * 1000)}")
    print(f"L001_CASES={cases}")


def run_injection(args):
    if args.mode == "inject-oracle":
        case = fixed_cases()[0]
        source = source_for(case)
        true_expected = checked_oracle(case)
        wrong_expected = "-1\n"
        assert true_expected != wrong_expected
        kind, details = run_profiles(args.compiler, args.work, source, wrong_expected)
        if kind != "oracle_mismatch":
            raise RuntimeError(f"oracle injection escaped detection: {kind}")
        minimized, attempts = minimize_oracle(args.compiler, args.work, source,
                                               wrong_expected, kind)
        path = retain_failure(args.failure_dir, case.name, kind, source, minimized,
                              details, "oracle", attempts)
        print(f"INJECTED_FAULT_CAUGHT=oracle artifact={path}")
    else:
        payload = malformed_payload(MALFORMED_SEEDS[0], 0)
        kind, details = check_malformed(args.compiler, args.work, payload, True)
        if kind != "unexpected_accept":
            raise RuntimeError(f"parser injection escaped detection: {kind}")
        minimized, attempts = minimize_malformed(args.compiler, args.work,
                                                  payload, kind, True)
        path = retain_failure(args.failure_dir, "malformed_parser_injection", kind,
                              INVALID_PREFIX + payload, minimized, details,
                              "parser", attempts)
        print(f"INJECTED_FAULT_CAUGHT=parser artifact={path}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--failure-dir", type=Path, required=True)
    parser.add_argument("--mode", choices=("smoke", "inject-oracle", "inject-parser"),
                        default="smoke")
    args = parser.parse_args()
    args.compiler = args.compiler.resolve()
    args.work.mkdir(parents=True, exist_ok=True)
    try:
        if args.mode == "smoke":
            run_smoke(args)
        else:
            run_injection(args)
            return 1
    except (RuntimeError, TimeoutFailure, ValueError, AssertionError) as error:
        print(f"differential fuzz failure: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
