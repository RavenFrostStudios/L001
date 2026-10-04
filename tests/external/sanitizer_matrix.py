#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Run generated M2 programs under GCC ASan and UBSan, retaining raw results."""

import base64
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time


ROOT = Path(__file__).resolve().parents[2]
WORK = Path.cwd()
SANITIZERS = {"asan": "address", "ubsan": "undefined"}
PROFILES = {"debug": "-O0", "optimized": "-O2"}


def case(group, name, status=0, stderr=b"", defines=()):
    return {"group": group, "name": name, "status": status,
            "stderr": stderr, "defines": tuple(defines)}


DROP = ("L001_TEST_DROP_TRACE",)
ARRAY_TRACE = ("L001_TEST_ARRAY_ALLOC_TRACE",)
TEXT_TRACE = ("L001_TEST_DROP_TRACE", "L001_TEST_TEXT_ALLOC_TRACE")
CASES = (
    case("m2_matrix", "records_calls"),
    case("m2_matrix", "borrow_paths"),
    case("m2_matrix", "array_paths"),
    case("m2_matrix", "text_paths", stderr=(b"drop:\xc3\xa9\xf0\x9f\x98\x80\0Z\n" * 4), defines=DROP),
    case("m2_matrix", "owned_paths", stderr=b"drop:yes\ndrop:yes\ndrop:unused\ndrop:start\ndrop:next\ndrop:start\ndrop:other\n", defines=DROP),
    case("m2_matrix", "error_paths", stderr=b"drop:inner\ndrop:outer\ndrop:payload\ndrop:inner\ndrop:payload\ndrop:inner\ndrop:outer\ndrop:failure\n", defines=DROP),
    case("m2_matrix", "empty_oob", 101, b"L001 runtime trap at source line 4\n"),
    case("m2_matrix", "full_oob", 101, b"L001 runtime trap at source line 4\n"),
    case("m2_matrix", "order_trap", 101, b"L001 runtime trap at source line 3: first field\n"),
    case("m2_matrix", "argument_trap", 101, b"L001 runtime trap at source line 2: first argument\n"),
    case("cleanup", "reverse", stderr=b"drop:second\ndrop:first\n", defines=DROP),
    case("cleanup", "branch", stderr=b"drop:one\ndrop:one\n", defines=DROP),
    case("cleanup", "early_return", 3, b"drop:inner\ndrop:outer\ndrop:outer\n", DROP),
    case("cleanup", "loop", 2, b"drop:body\ndrop:body\ndrop:outer\n", DROP),
    case("cleanup", "loop_return", 3, b"drop:body\ndrop:outer\ndrop:body\ndrop:outer\n", DROP),
    case("cleanup", "replace", 2, b"drop:old\ndrop:new\n", DROP),
    case("cleanup", "field_replace", stderr=b"drop:a\ndrop:b\ndrop:c\n", defines=DROP),
    case("text_runtime", "unicode_nul"),
    case("text_runtime", "lifetime", stderr=b"alloc:4\ndrop:a\0\xc3\xa9\ndrop:a\0\xc3\xa9\nfree:4\ndrop:\xc3\xa9\ndrop:a\0\n", defines=TEXT_TRACE),
    case("text_runtime", "record_lifetime", stderr=b"alloc:2\ndrop:x\ndrop:y\ndrop:xy\ndrop:xy\nfree:2\n", defines=TEXT_TRACE),
    case("text_runtime", "nested_concat", stderr=b"alloc:2\ndrop:a\ndrop:b\nalloc:3\ndrop:ab\nfree:2\ndrop:c\ndrop:abc\nfree:3\n", defines=TEXT_TRACE),
    case("array_runtime", "empty", stderr=b"array_alloc:4\narray_free:4\n", defines=ARRAY_TRACE),
    case("array_runtime", "growth", stderr=b"array_alloc:4\narray_alloc:8\narray_alloc:16\narray_alloc:32\narray_alloc:64\narray_alloc:128\narray_alloc:2048\narray_free:2048\n", defines=ARRAY_TRACE),
    case("array_runtime", "ownership", stderr=b"array_alloc:4\narray_alloc:4\narray_free:4\narray_free:4\n", defines=ARRAY_TRACE),
    case("array_runtime", "borrow_mut"),
    case("array_runtime", "oob_empty", 101, b"L001 runtime trap at source line 4\n"),
    case("question_mark", "owned_match", stderr=b"drop:yes\ndrop:unused\ndrop:right\ndrop:left\n", defines=DROP),
    case("question_mark", "propagate", stderr=b"drop:payload\ndrop:local\ndrop:local\ndrop:failure\n", defines=DROP),
    case("question_mark", "record_cleanup", stderr=b"drop:tail\ndrop:error\n", defines=DROP),
    case("question_mark", "heap_owned", stderr=b"drop:b\ndrop:a\ndrop:b\ndrop:a\ndrop:b\ndrop:a\ndrop:ab\ndrop:ab\ndrop:ab\n", defines=DROP),
    case("question_mark", "inflight_argument", stderr=b"drop:xx\ndrop:x\ndrop:xx\ndrop:x\ndrop:fail\n", defines=DROP),
    case("question_mark", "inflight_record", stderr=b"drop:field\ndrop:field\ndrop:fail\n", defines=DROP),
    case("question_mark", "inflight_control", stderr=b"drop:loop-fail\ndrop:index-fail\n", defines=DROP),
)


class GateFailure(Exception):
    pass


def require(condition, message):
    if not condition:
        raise GateFailure(message)


def validate_inventory(cases=CASES, root=ROOT):
    groups = {item["group"] for item in cases}
    require(groups == {"m2_matrix", "cleanup", "text_runtime", "array_runtime",
                       "question_mark"}, "sanitizer fixture group missing")
    names = [(item["group"], item["name"]) for item in cases]
    require(len(names) == len(set(names)), "duplicate sanitizer fixture")
    require(len(cases) >= 30, "sanitizer matrix is too small")
    require(any(item["status"] == 101 for item in cases), "trap coverage missing")
    for group, name in names:
        require((root / "tests/fixtures" / group / f"{name}.l001").is_file(),
                f"fixture missing: {group}/{name}")


def parse_m2_count(output):
    matches = re.findall(rb"(?m)^L001_CASES=([0-9]+)$", output)
    require(len(matches) == 1 and int(matches[0]) > 0,
            "Section 24 M2 suite did not report one positive case count")
    return int(matches[0])


def check_execution(item, status, stdout, stderr):
    require(status == item["status"],
            f"{item['group']}/{item['name']}: exit {status}, expected {item['status']}")
    require(stdout == b"", f"{item['group']}/{item['name']}: unexpected stdout")
    require(stderr == item["stderr"],
            f"{item['group']}/{item['name']}: unexpected stderr or sanitizer report")


def encoded(data):
    return {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(),
            "base64": base64.b64encode(data).decode("ascii"),
            "preview": data[:1024].decode("utf-8", errors="replace")}


def run(argv, *, env=None, timeout=90):
    started = time.monotonic()
    try:
        result = subprocess.run(argv, cwd=WORK, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, timeout=timeout, check=False)
    except subprocess.TimeoutExpired as exc:
        raise GateFailure(f"timed out: {' '.join(argv)}") from exc
    return {"argv": argv, "exitStatus": result.returncode,
            "seconds": round(time.monotonic() - started, 3),
            "stdout": encoded(result.stdout), "stderr": encoded(result.stderr)}, result


def write_reports(report, logs):
    (WORK / "sanitizer-results.json").write_text(
        json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    with (WORK / "sanitizer-logs.jsonl").open("w", encoding="utf-8") as stream:
        for entry in logs:
            stream.write(json.dumps(entry, sort_keys=True) + "\n")


def main():
    report = {"version": 1, "gateId": "l001-m2-sanitizers", "status": "failed",
              "profiles": list(PROFILES), "sanitizers": list(SANITIZERS),
              "fixtureGroups": {}, "m2LocalCases": 0, "sanitizedCases": 0,
              "cases": [], "error": None}
    logs = []
    try:
        validate_inventory()
        build_env = os.environ.copy()
        build_env.pop("L001_TEST_COMPILER", None)
        build_log, built = run(["bash", "tests/build_compiler.sh", "l001c"],
                               env=build_env, timeout=300)
        logs.append({"step": "build_compiler", **build_log})
        require(built.returncode == 0, "compiler build failed")
        require((WORK / "l001c").is_file(), "compiler binary missing")
        report["compilerSha256"] = hashlib.sha256((WORK / "l001c").read_bytes()).hexdigest()

        m2_env = os.environ.copy()
        m2_env["L001_TEST_COMPILER"] = str(WORK / "l001c")
        m2_log, m2 = run(["bash", "tests/m2_matrix.sh"], env=m2_env, timeout=600)
        logs.append({"step": "section_24_matrix", **m2_log})
        require(m2.returncode == 0, "Section 24 M2 matrix failed")
        report["m2LocalCases"] = parse_m2_count(m2.stdout)

        out_dir = WORK / "generated"
        out_dir.mkdir()
        for item in CASES:
            group, name = item["group"], item["name"]
            fixture = ROOT / "tests/fixtures" / group / f"{name}.l001"
            c_path = out_dir / f"{group}-{name}.c"
            emit_log, emitted = run([str(WORK / "l001c"), "emit", str(fixture),
                                     "--kind", "c"], timeout=45)
            logs.append({"step": "emit", "fixture": f"{group}/{name}", **emit_log})
            require(emitted.returncode == 0 and emitted.stdout,
                    f"C emission failed: {group}/{name}")
            c_path.write_bytes(emitted.stdout)
            source_hash = hashlib.sha256(fixture.read_bytes()).hexdigest()
            c_hash = hashlib.sha256(emitted.stdout).hexdigest()
            for profile, optimize in PROFILES.items():
                for sanitizer, flag in SANITIZERS.items():
                    binary = out_dir / f"{group}-{name}-{profile}-{sanitizer}"
                    compile_argv = ["gcc", "-std=c17", optimize, "-g",
                                    "-fno-fast-math", "-fno-unsafe-math-optimizations",
                                    "-ffp-contract=off", "-fno-omit-frame-pointer",
                                    f"-fsanitize={flag}", "-fno-sanitize-recover=all",
                                    *[f"-D{define}" for define in item["defines"]],
                                    str(c_path), "-o", str(binary)]
                    compile_log, compiled = run(compile_argv, timeout=90)
                    logs.append({"step": "compile", "fixture": f"{group}/{name}",
                                 "profile": profile, "sanitizer": sanitizer, **compile_log})
                    require(compiled.returncode == 0,
                            f"sanitized C compilation failed: {group}/{name}/{profile}/{sanitizer}")
                    runtime_env = os.environ.copy()
                    runtime_env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
                    runtime_env["UBSAN_OPTIONS"] = "halt_on_error=1:print_stacktrace=1"
                    execute_log, executed = run([str(binary)], env=runtime_env, timeout=30)
                    logs.append({"step": "execute", "fixture": f"{group}/{name}",
                                 "profile": profile, "sanitizer": sanitizer, **execute_log})
                    check_execution(item, executed.returncode,
                                    executed.stdout, executed.stderr)
                    report["cases"].append({
                        "fixture": f"{group}/{name}", "profile": profile,
                        "sanitizer": sanitizer, "expectedStatus": item["status"],
                        "exitStatus": executed.returncode, "sourceSha256": source_hash,
                        "generatedCSha256": c_hash,
                        "binarySha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
                        "stdout": encoded(executed.stdout), "stderr": encoded(executed.stderr)})
                    report["fixtureGroups"][group] = report["fixtureGroups"].get(group, 0) + 1
                    report["sanitizedCases"] += 1
        require(report["sanitizedCases"] == len(CASES) * len(PROFILES) * len(SANITIZERS),
                "sanitizer matrix skipped a case")
        report["status"] = "passed"
        print(f"M2_LOCAL_CASES={report['m2LocalCases']}")
        print(f"M2_SANITIZED_CASES={report['sanitizedCases']}")
        return 0
    except (GateFailure, OSError) as exc:
        report["error"] = str(exc)
        print(f"M2 sanitizer gate failed: {exc}", file=sys.stderr)
        return 1
    finally:
        write_reports(report, logs)


if __name__ == "__main__":
    sys.exit(main())
