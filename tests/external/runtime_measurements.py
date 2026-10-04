#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""External native runtime measurement gate with independent result validation."""

import base64
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import statistics
import subprocess
import sys
import tarfile
import time


ROOT = Path(__file__).resolve().parents[2]
WORK = Path.cwd()
sys.path.insert(0, str(ROOT / "benchmarks/runtime"))
from native_sources import cpp_source, l001_source  # noqa: E402
from reference import FAMILIES, calculate, canonical, checksum, file_bytes  # noqa: E402
from run import load_cases  # noqa: E402


WARMUPS = 1
REPEATS = 3
IMPLEMENTATIONS = ("l001", "checked_cpp")
BUILD_FLAGS = {
    "l001": ["--release", "--cc", "gcc"],
    "checked_cpp": ["-std=c++20", "-O2", "-fno-fast-math", "-ffp-contract=off"],
}


class GateFailure(ValueError):
    pass


def require(condition, reason):
    if not condition:
        raise GateFailure(reason)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def hex_file(path):
    return sha256(Path(path).read_bytes())


def output(data):
    return {"base64": base64.b64encode(data).decode("ascii"),
            "sha256": sha256(data), "bytes": len(data),
            "preview": data[:2048].decode("utf-8", errors="replace")}


def invoke(argv, *, input_data=b"", timeout=120, env=None):
    started = time.monotonic_ns()
    try:
        process = subprocess.run(argv, cwd=WORK, input=input_data, env=env,
                                 capture_output=True, timeout=timeout, check=False)
    except subprocess.TimeoutExpired as exc:
        raise GateFailure(f"command timed out: {argv}") from exc
    except OSError as exc:
        raise GateFailure(f"command unavailable: {argv}: {exc}") from exc
    return {"argv": argv, "exitStatus": process.returncode,
            "wallNs": time.monotonic_ns() - started,
            "stdout": output(process.stdout), "stderr": output(process.stderr)}


def lines(stdout, count):
    require(stdout.endswith(b"\n"), "native output lacks final newline")
    rows = stdout[:-1].split(b"\n")
    require(len(rows) == count, "native output has wrong field count")
    result = []
    for row in rows:
        require(re.fullmatch(rb"-?[0-9]+", row) is not None,
                "native output has nondecimal field")
        result.append(int(row))
    return result


def parse_observed(case, stdout):
    family = case["workload"]
    if family == "checked_accumulation":
        total, count = lines(stdout, 2)
        return {"sum": total, "count": count}
    if family == "packed_traversal":
        total, weighted, last = lines(stdout, 3)
        return {"sum": total, "weighted": weighted, "last": last}
    if family == "heapsort":
        require(stdout.endswith(b"\n"), "heapsort output lacks final newline")
        rows = stdout[:-1].split(b"\n")
        require(rows and re.fullmatch(rb"[0-9]+", rows[0]) is not None,
                "heapsort length missing")
        length = int(rows[0])
        values = lines(stdout, length + 1)[1:]
        return {"n": length, "values": values}
    if family == "text_concat":
        require(stdout.endswith(b"\n"), "Text output lacks final newline")
        value = stdout[:-1]
        value.decode("utf-8", errors="strict")
        return {"byte_len": len(value), "bytes_hex": value.hex()}
    if family == "array_growth_clone":
        original_sum, clone_sum, clone_len, last = lines(stdout, 4)
        return {"original_sum": original_sum, "clone_sum": clone_sum,
                "clone_len": clone_len, "original_last": last}
    if family == "file_processing":
        count, total, weighted = lines(stdout, 3)
        return {"lines": count, "sum": total, "weighted": weighted}
    raise GateFailure(f"unknown workload: {family}")


def validate_sample(case, expected, sample):
    require(sample.get("status") == "passed" and sample.get("exitStatus") == 0,
            "failed or fabricated native sample")
    require(type(sample.get("wallNs")) is int and sample["wallNs"] > 0,
            "sample missing timing")
    require(type(sample.get("rssKiB")) is int and sample["rssKiB"] > 0,
            "sample missing RSS measurement")
    require(isinstance(sample.get("argv"), list) and sample["argv"],
            "sample missing exact command")
    require(sample.get("stderr", {}).get("bytes") == 0,
            "native execution emitted stderr")
    encoded = sample.get("stdout", {})
    try:
        stdout = base64.b64decode(encoded["base64"], validate=True)
    except (KeyError, ValueError) as exc:
        raise GateFailure("sample stdout is invalid") from exc
    require(encoded.get("sha256") == sha256(stdout) and
            encoded.get("bytes") == len(stdout), "sample stdout hash/length mismatch")
    observed = parse_observed(case, stdout)
    require(canonical(observed) == canonical(expected),
            f"output mismatch: {case['id']}")
    require(sample.get("observedChecksum") == checksum(observed) == checksum(expected),
            "sample checksum mismatch")


def validate_native_source(case, name, artifact, root):
    expected_kind = "l001_generated_c17" if name == "l001" else "checked_cpp20_reference"
    require(artifact.get("kind") == expected_kind,
            "fake candidate is not native implementation")
    source = root / artifact.get("sourcePath", "")
    expected_source = l001_source(case) if name == "l001" else cpp_source(case)
    require(source.is_file() and source.read_text(encoding="utf-8") == expected_source,
            "native source does not match reviewed workload implementation")


def validate_report(report, samples, cases, root=WORK):
    require(report.get("version") == 1 and report.get("gateId") == "l001-runtime-measurements"
            and report.get("status") == "passed", "runtime report is not a passed gate")
    require(report.get("resultClass") == "raw_measurements_only" and
            report.get("claims") == [], "runtime report contains unsupported claim")
    require(report.get("parameters") == {"warmups": WARMUPS, "repeats": REPEATS},
            "runtime report has invalid repetition settings")
    environment = report.get("environment", {})
    for key in ("platform", "machine", "cpuModel", "memoryMethod",
                "gccPath", "gxxPath", "timePath", "tasksetPath"):
        require(environment.get(key), f"runtime environment missing {key}")
    require(type(environment.get("cpuAffinity")) is int and
            environment["cpuAffinity"] >= 0, "runtime environment missing cpuAffinity")
    require(environment["memoryMethod"] == "gnu-time-maxrss-kib-per-process",
            "runtime memory method is not instrumented")
    versions = report.get("toolVersions", {})
    require(all(versions.get(key) for key in ("gcc", "gxx", "l001c", "gnu_time", "taskset")),
            "runtime tool versions are missing")
    require(report.get("manifestSha256") == hex_file(root / "benchmarks/runtime/cases.json"),
            "runtime input manifest changed")
    builds = report.get("compilerBuild")
    require(isinstance(builds, dict) and builds.get("exitStatus") == 0 and
            type(builds.get("wallNs")) is int and builds["wallNs"] > 0,
            "compiler build metadata missing")
    expected_ids = {case["id"] for case in cases}
    require(len(cases) >= 12 and {case["workload"] for case in cases} == FAMILIES,
            "runtime case manifest omitted a workload")
    reported = report.get("cases", [])
    require(len(reported) == len(cases) and
            {item.get("id") for item in reported} == expected_ids,
            "runtime report skipped a case")
    expected_samples = len(cases) * len(IMPLEMENTATIONS) * (WARMUPS + REPEATS)
    require(len(samples) == expected_samples and report.get("sampleCount") == expected_samples,
            "runtime report skipped a sample")
    by_id = {case["id"]: case for case in cases}
    for item in reported:
        case = by_id[item["id"]]
        require(item.get("workload") == case["workload"] and
                item.get("status") == "passed" and
                item.get("expectedChecksum"), "case metadata missing")
        fixture = file_bytes(case["input"]) if case["workload"] == "file_processing" else None
        expected = calculate(case["workload"], case["input"], fixture)
        require(item["expectedChecksum"] == checksum(expected), "oracle checksum mismatch")
        if fixture is not None:
            require(item.get("fixtureSha256") == sha256(fixture), "file fixture hash mismatch")
        implementations = item.get("implementations", {})
        require(set(implementations) == set(IMPLEMENTATIONS),
                "fake or missing native implementation")
        for name, artifact in implementations.items():
            validate_native_source(case, name, artifact, root)
            for suffix in ("source", "binary"):
                path = root / artifact.get(suffix + "Path", "")
                require(path.is_file() and artifact.get(suffix + "Sha256") == hex_file(path),
                        f"native {suffix} missing or changed")
            build = artifact.get("build", {})
            require(build.get("exitStatus") == 0 and type(build.get("wallNs")) is int
                    and build["wallNs"] > 0 and isinstance(build.get("argv"), list)
                    and build["argv"], "native build metadata missing")
            require(artifact.get("flags") == BUILD_FLAGS[name],
                    "native build flags changed")
    seen = set()
    for sample in samples:
        case_id = sample.get("caseId")
        require(case_id in by_id and sample.get("implementation") in IMPLEMENTATIONS,
                "sample has unknown case or fake implementation")
        phase = sample.get("phase")
        iteration = sample.get("iteration")
        limit = WARMUPS if phase == "warmup" else REPEATS if phase == "measurement" else -1
        require(type(iteration) is int and 0 <= iteration < limit,
                "sample phase/index invalid")
        key = (case_id, sample["implementation"], phase, iteration)
        require(key not in seen, "duplicate runtime sample")
        seen.add(key)
        case = by_id[case_id]
        artifact = next(item for item in reported if item["id"] == case_id)["implementations"][sample["implementation"]]
        binary = str(root / artifact["binaryPath"])
        expected_argv = [environment["timePath"], "-f", "%M", "-o"]
        require(sample["argv"][:4] == expected_argv and
                sample["argv"][5:9] == [environment["tasksetPath"], "-c",
                                          str(environment["cpuAffinity"]), binary],
                "sample did not run the pinned native binary")
        fixture = file_bytes(case["input"]) if case["workload"] == "file_processing" else None
        expected = calculate(case["workload"], case["input"], fixture)
        validate_sample(case, expected, sample)
        if fixture is not None:
            require(sample.get("fixtureSha256After") == sha256(fixture),
                    "benchmark input file changed")
    require(len(seen) == expected_samples, "runtime sample coverage incomplete")


def validate_existing(workspace):
    workspace = Path(workspace).resolve()
    report = json.loads((workspace / "runtime-results.json").read_text(encoding="utf-8"))
    samples = [json.loads(line) for line in
               (workspace / "runtime-raw.jsonl").read_text(encoding="utf-8").splitlines()]
    cases = load_cases(workspace / "benchmarks/runtime/cases.json")
    validate_report(report, samples, cases, root=workspace)
    require((workspace / "runtime-native-artifacts.tar").is_file(),
            "native source/binary archive missing")
    return report


def tool_version(argv):
    command = invoke(argv, timeout=20)
    require(command["exitStatus"] == 0 and command["stdout"]["bytes"] > 0,
            f"tool version unavailable: {argv}")
    return base64.b64decode(command["stdout"]["base64"]).decode("utf-8", "replace").splitlines()[0]


def host_environment():
    gcc = shutil.which("gcc")
    gxx = shutil.which("g++")
    taskset = shutil.which("taskset")
    gnu_time = Path("/usr/bin/time")
    require(gcc and gxx and taskset and gnu_time.is_file(),
            "GCC/G++/taskset/GNU time required for native measurements")
    affinity = sorted(os.sched_getaffinity(0))
    require(affinity, "CPU affinity unavailable")
    cpu_model = "unknown"
    cpuinfo = Path("/proc/cpuinfo")
    if cpuinfo.is_file():
        for line in cpuinfo.read_text(errors="replace").splitlines():
            if line.startswith("model name"):
                cpu_model = line.partition(":")[2].strip()
                break
    require(cpu_model != "unknown", "CPU model unavailable")
    return {"platform": platform.platform(), "machine": platform.machine(),
            "cpuModel": cpu_model, "cpuAffinity": affinity[0],
            "availableAffinity": affinity, "memoryMethod": "gnu-time-maxrss-kib-per-process",
            "gccPath": gcc, "gxxPath": gxx, "tasksetPath": taskset,
            "timePath": str(gnu_time), "locale": "C"}


def archive_artifacts(directory, target):
    with tarfile.open(target, "w") as stream:
        for path in sorted(directory.rglob("*")):
            if path.is_file() and path.suffix in (".l001", ".cpp", ".c", ".txt", ".rss", ""):
                stream.add(path, arcname=path.relative_to(WORK))


def main():
    report = {"version": 1, "gateId": "l001-runtime-measurements",
              "status": "failed", "resultClass": "raw_measurements_only",
              "claims": [], "parameters": {"warmups": WARMUPS, "repeats": REPEATS},
              "cases": [], "sampleCount": 0, "error": None}
    raw = []
    try:
        cases = load_cases(ROOT / "benchmarks/runtime/cases.json")
        report["manifestSha256"] = hex_file(ROOT / "benchmarks/runtime/cases.json")
        host = host_environment()
        report["environment"] = host
        report["toolVersions"] = {
            "gcc": tool_version(["gcc", "--version"]),
            "gxx": tool_version(["g++", "--version"]),
            "gnu_time": tool_version([host["timePath"], "--version"]),
            "taskset": tool_version([host["tasksetPath"], "--version"]),
        }
        env = os.environ.copy()
        env["LC_ALL"] = "C"
        env.pop("L001_TEST_COMPILER", None)
        build = invoke(["bash", "tests/build_compiler.sh", "l001c"], env=env, timeout=300)
        report["compilerBuild"] = build
        require(build["exitStatus"] == 0 and (WORK / "l001c").is_file(),
                "L001 compiler build failed")
        report["toolVersions"]["l001c"] = tool_version([str(WORK / "l001c"), "version"])
        host["l001cSha256"] = hex_file(WORK / "l001c")
        native = WORK / "native"
        native.mkdir()
        for case in cases:
            case_id = case["id"]
            fixture = file_bytes(case["input"]) if case["workload"] == "file_processing" else None
            expected = calculate(case["workload"], case["input"], fixture)
            fixture_path = native / f"{case_id}.txt"
            if fixture is not None:
                fixture_path.write_bytes(fixture)
            summary = {"id": case_id, "workload": case["workload"],
                       "input": case["input"], "status": "failed",
                       "expectedChecksum": checksum(expected),
                       "fixtureSha256": sha256(fixture) if fixture is not None else None,
                       "implementations": {}}
            report["cases"].append(summary)
            for name in IMPLEMENTATIONS:
                source = native / f"{case_id}-{name}.{'l001' if name == 'l001' else 'cpp'}"
                source.write_text(l001_source(case) if name == "l001" else cpp_source(case),
                                  encoding="utf-8")
                binary = native / f"{case_id}-{name}"
                if name == "l001":
                    command = [str(WORK / "l001c"), "build", str(source), "-o", str(binary),
                               *BUILD_FLAGS[name]]
                else:
                    command = ["g++", *BUILD_FLAGS[name], str(source), "-o", str(binary)]
                build_command = [host["tasksetPath"], "-c", str(host["cpuAffinity"]), *command]
                build_result = invoke(build_command, env=env, timeout=180)
                require(build_result["exitStatus"] == 0 and binary.is_file(),
                        f"native build failed: {case_id}/{name}: {build_result['stderr']['preview']}")
                summary["implementations"][name] = {
                    "kind": "l001_generated_c17" if name == "l001" else "checked_cpp20_reference",
                    "sourcePath": str(source.relative_to(WORK)),
                    "sourceSha256": hex_file(source),
                    "binaryPath": str(binary.relative_to(WORK)),
                    "binarySha256": hex_file(binary), "flags": BUILD_FLAGS[name],
                    "build": build_result}
                for phase, count in (("warmup", WARMUPS), ("measurement", REPEATS)):
                    for index in range(count):
                        rss_path = native / f"{case_id}-{name}-{phase}-{index}.rss"
                        argv = [host["timePath"], "-f", "%M", "-o", str(rss_path),
                                host["tasksetPath"], "-c", str(host["cpuAffinity"]),
                                str(binary)]
                        if fixture is not None:
                            argv.append(str(fixture_path))
                        result = invoke(argv, env=env, timeout=60)
                        require(result["exitStatus"] == 0 and result["stderr"]["bytes"] == 0,
                                f"native run failed: {case_id}/{name}/{phase}/{index}")
                        require(rss_path.is_file(), "GNU time omitted RSS artifact")
                        rss = rss_path.read_text().strip()
                        require(re.fullmatch(r"[0-9]+", rss) is not None and int(rss) > 0,
                                "invalid or zero peak RSS")
                        sample = {"caseId": case_id, "implementation": name,
                                  "phase": phase, "iteration": index,
                                  "status": "passed", "exitStatus": result["exitStatus"],
                                  "argv": argv, "wallNs": result["wallNs"],
                                  "rssKiB": int(rss), "stdout": result["stdout"],
                                  "stderr": result["stderr"],
                                  "observedChecksum": None,
                                  "fixtureSha256After": hex_file(fixture_path) if fixture is not None else None}
                        observed = parse_observed(case,
                                                  base64.b64decode(result["stdout"]["base64"]))
                        sample["observedChecksum"] = checksum(observed)
                        validate_sample(case, expected, sample)
                        if fixture is not None:
                            require(sample["fixtureSha256After"] == sha256(fixture),
                                    "benchmark file input changed")
                        raw.append(sample)
            summary["status"] = "passed"
        report["sampleCount"] = len(raw)
        report["status"] = "passed"
        validate_report(report, raw, cases)
        archive_artifacts(native, WORK / "runtime-native-artifacts.tar")
        print(f"RUNTIME_WORKLOADS={len(FAMILIES)}")
        print(f"RUNTIME_CASES={len(cases)}")
        print(f"RUNTIME_RAW_SAMPLES={len(raw)}")
        return 0
    except (GateFailure, OSError, ValueError, UnicodeError, KeyError) as exc:
        report["error"] = str(exc)
        report["status"] = "failed"
        print(f"runtime measurement gate failed: {exc}", file=sys.stderr)
        return 1
    finally:
        (WORK / "runtime-results.json").write_text(
            json.dumps(report, indent=2, sort_keys=True, ensure_ascii=False) + "\n",
            encoding="utf-8")
        with (WORK / "runtime-raw.jsonl").open("w", encoding="utf-8") as stream:
            for sample in raw:
                stream.write(json.dumps(sample, sort_keys=True, ensure_ascii=False) + "\n")


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "validate":
        try:
            existing = validate_existing(sys.argv[2])
            print(f"RUNTIME_REPORT=valid cases={len(existing['cases'])} samples={existing['sampleCount']}")
            sys.exit(0)
        except (GateFailure, OSError, ValueError, KeyError, UnicodeError) as exc:
            print(f"runtime report validation failed: {exc}", file=sys.stderr)
            sys.exit(1)
    sys.exit(main())
