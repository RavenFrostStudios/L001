#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Static M5 handoff checks; never executes external evidence gates."""

import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

import yaml


ROOT = Path(__file__).resolve().parents[1]


def main():
    count = 0

    def require(condition, message):
        nonlocal count
        assert condition, message
        count += 1

    presets = json.loads((ROOT / "CMakePresets.json").read_text())
    require(presets["version"] == 2, "presets require the CMake 3.20-compatible format")
    require(presets["cmakeMinimumRequired"] == {"major": 3, "minor": 20, "patch": 0},
            "preset minimum and documented version differ")
    configure = {item["name"]: item for item in presets["configurePresets"]}
    builds = {item["name"]: item for item in presets["buildPresets"]}
    require(set(configure) == {"debug", "release", "sanitizer"}, "missing configure preset")
    require(set(builds) == set(configure), "missing build preset")
    for name, item in configure.items():
        require(item["generator"] == "Ninja", f"{name} must use Ninja")
        require(item["binaryDir"] == f"${{sourceDir}}/build/{name}",
                f"{name} build directory is not project-scoped")
        require("/build/" in (ROOT / ".gitignore").read_text(),
                "generated preset outputs should stay ignored")
        require(builds[name]["configurePreset"] == name, f"{name} build preset mismatch")
    require(configure["debug"]["cacheVariables"]["CMAKE_BUILD_TYPE"] == "Debug",
            "debug preset has wrong build type")
    require(configure["release"]["cacheVariables"]["CMAKE_BUILD_TYPE"] == "Release",
            "release preset has wrong build type")
    sanitizer = configure["sanitizer"]["cacheVariables"]
    require(sanitizer["CMAKE_BUILD_TYPE"] == "Debug", "sanitizer requires debug symbols")
    require("-fsanitize=address,undefined" in sanitizer["CMAKE_CXX_FLAGS"],
            "sanitizer compile flags missing")
    require("-fsanitize=address,undefined" in sanitizer["CMAKE_EXE_LINKER_FLAGS"],
            "sanitizer link flags missing")

    cmake_text = (ROOT / "CMakeLists.txt").read_text()
    target = re.search(r"add_executable\(l001c\s+(.*?)\)", cmake_text, re.S)
    require(target is not None, "CMake compiler target is missing")
    sources = shlex.split(target.group(1))
    for source in sources:
        require((ROOT / source).is_file(), f"missing CMake source: {source}")
    require(set(sources) == {str(path.relative_to(ROOT)) for path in (ROOT / "compiler").glob("*.cpp")},
            "CMake target omits a compiler translation unit")
    require("if(MSVC)" in cmake_text and "/W4" in cmake_text,
            "Windows warning flags are not selected conditionally")

    workflow = yaml.safe_load((ROOT / ".github/workflows/external-gates.yml").read_text())
    require(set(workflow["on"]) == {"workflow_dispatch"}, "CI must remain manual-only")
    require(workflow["permissions"] == {"contents": "read"}, "CI permissions are too broad")
    jobs = workflow["jobs"]
    require(set(jobs) == {"linux-gcc-clean-checkout", "linux-clang-lld-probe",
                          "linux-sanitized-compiler-probe", "windows-compile-probe",
                          "linux-clang-lld-parity", "linux-openblas-probe"},
            "external gate job set changed")
    for name, job in jobs.items():
        require(any(step.get("uses") == "actions/checkout@v7" for step in job["steps"]),
                f"{name} does not check out source")
        require(all(isinstance(step.get("run", step.get("uses")), str) for step in job["steps"]),
                f"{name} has an invalid step")
    for name, condition in (("linux-clang-lld-probe", "run_clang"),
                            ("linux-sanitized-compiler-probe", "run_sanitizer"),
                            ("windows-compile-probe", "run_windows"),
                            ("linux-clang-lld-parity", "run_clang_parity"),
                            ("linux-openblas-probe", "run_openblas")):
        require(jobs[name]["if"] == "${{ inputs." + condition + " }}",
                f"{name} must be an explicit opt-in")
        require(workflow["on"]["workflow_dispatch"]["inputs"][condition]["default"] is False,
                f"{name} default must remain off")
    commands = {name: "\n".join(step.get("run", "") for step in job["steps"])
                for name, job in jobs.items()}
    require("bash tests/all.sh" in commands["linux-gcc-clean-checkout"],
            "clean checkout must run the counted GCC suite")
    for name in ("linux-gcc-clean-checkout", "linux-sanitized-compiler-probe"):
        require(any("apt-get install" in step.get("run", "") and
                    "ripgrep" in step["run"] for step in jobs[name]["steps"]),
                f"{name} must install the suite's ripgrep dependency")
    require("cmake --preset debug" in commands["linux-gcc-clean-checkout"],
            "clean checkout does not use the debug preset")
    require("doctor --cc clang" in commands["linux-clang-lld-probe"] and
            "examples/m0_exit.l001" in commands["linux-clang-lld-probe"],
            "Clang job must remain a narrow M0 probe")
    require("ld.lld --version" in commands["linux-clang-lld-probe"],
            "Clang job does not record linker version")
    require("cmake --preset sanitizer" in commands["linux-sanitized-compiler-probe"] and
            "L001_TEST_COMPILER" in commands["linux-sanitized-compiler-probe"],
            "sanitizer job does not use the instrumented compiler")
    require("gcc --version" in commands["linux-sanitized-compiler-probe"],
            "sanitizer job does not record compiler version")
    require("cmake --version" in commands["windows-compile-probe"],
            "Windows job does not record build tool version")
    require(jobs["windows-compile-probe"]["runs-on"] == "windows-2022",
            "Windows support matrix must have a pinned runner target")
    require("tests\\external\\windows-matrix.cmd" in commands["windows-compile-probe"],
            "Windows acceptance matrix is missing")
    require(any(step.get("uses") == "actions/upload-artifact@v7"
                and step.get("with", {}).get("if-no-files-found") == "error"
                for step in jobs["windows-compile-probe"]["steps"]),
            "Windows evidence must be retained and fail on absent artifacts")
    require("clang_parity.py" in commands["linux-clang-lld-parity"] and
            ("ld.lld" in commands["linux-clang-lld-parity"] or "lld" in commands["linux-clang-lld-parity"]),
            "Clang parity job must invoke clang_parity.py with LLD installed")
    parity_steps = jobs["linux-clang-lld-parity"]["steps"]
    parity_upload = next(s["with"] for s in parity_steps if s.get("uses") == "actions/upload-artifact@v7")
    require(parity_upload["path"] == "${{ steps.parity.outputs.paths }}" and
            parity_upload["if-no-files-found"] == "error" and
            '*plan["artifacts"]' in next(s["run"] for s in parity_steps if s.get("id") == "parity"),
            "parity upload must follow the complete worker artifact inventory")
    require("libopenblas-dev" in commands["linux-openblas-probe"] and
            "--tensor-backend blas" in commands["linux-openblas-probe"],
            "OpenBLAS probe must install libopenblas-dev and exercise --tensor-backend blas")
    for path in ("tests/all.sh", "tests/build_compiler.sh", "examples/m0_exit.l001",
                 "schemas/capabilities-v1.json", "schemas/capabilities-report-v1.json",
                 "docs/reference.md", "docs/feature-map.json", "docs/limitations.md",
                 "docs/DEPENDENCIES.md", "docs/local-handoff.md",
                 "docs/decisions/0049-local-handoff.md"):
        require((ROOT / path).exists(), f"handoff path is missing: {path}")

    for name in ("README.md", "docs/limitations.md", "docs/local-handoff.md",
                 "docs/decisions/0049-local-handoff.md"):
        path = ROOT / name
        for link in re.findall(r"\]\(([^)]+)\)", path.read_text()):
            if "://" in link or link.startswith("#"):
                continue
            target = (path.parent / link.split("#", 1)[0]).resolve()
            require(target.is_relative_to(ROOT) and target.exists(),
                    f"broken local link in {name}: {link}")

    compiler = os.environ.get("L001_TEST_COMPILER")
    if not compiler:
        raise AssertionError("local handoff suite requires the aggregate's shared compiler")
    actual_process = subprocess.run([compiler, "capabilities", "--json"], cwd=ROOT,
                                    capture_output=True, text=True, timeout=10)
    require(actual_process.returncode == 0 and not actual_process.stderr,
            "compiler capability command failed")
    actual = json.loads(actual_process.stdout)
    snapshot = json.loads((ROOT / "schemas/capabilities-v1.json").read_text())
    require(actual == snapshot, "compiler capabilities differ from checked snapshot")
    with tempfile.TemporaryDirectory(prefix="l001-handoff-") as directory:
        output = Path(directory) / "actual.json"
        output.write_text(actual_process.stdout)
        validated = subprocess.run([sys.executable, str(ROOT / "tests/validate_diagnostics.py"),
                                    str(ROOT / "schemas/capabilities-report-v1.json"),
                                    str(output), str(ROOT / "schemas/capabilities-v1.json")],
                                   cwd=ROOT, capture_output=True, text=True, timeout=10)
        require(validated.returncode == 0, f"capability schema invalid: {validated.stderr}")
    feature_map = json.loads((ROOT / "docs/feature-map.json").read_text())
    names = [item for group in feature_map["groups"] for item in group["implemented"]]
    require(len(names) == len(set(names)) and set(names) == set(actual["implemented"]),
            "implemented capabilities differ from counted feature map")
    require(set(feature_map["unsupported"]) == set(actual["unsupported"]),
            "unsupported capabilities differ from feature map")
    require(set(feature_map["experimental"]) == set(actual["experimental"]),
            "experimental capabilities differ from feature map")
    verification = actual["verification"]
    require(verification["M5"] == "local_handoff_external_evidence_snapshot_specific",
            "M5 status overclaims evidence")
    for gate in ("clang_lld_gate", "m2_sanitizer_full_gate", "windows_build_gate",
                 "clean_checkout_ci", "agent_provider_benchmark", "runtime_memory_benchmark"):
        require(verification[gate] == "consult_snapshot_evidence",
                f"{gate} must not embed an unscoped pass or erase historical evidence")
    require(verification["full_baseline"] == "not_implemented", "baseline is overclaimed")
    require("windows_target" in actual["unsupported"] and
            "formal_verification" in actual["unsupported"], "deferred features overclaimed")

    if shutil.which("cmake"):
        parsed = subprocess.run(["cmake", "--list-presets"], cwd=ROOT,
                                capture_output=True, text=True, timeout=20)
        require(parsed.returncode == 0, f"CMake rejected presets: {parsed.stderr}")
        print("CMAKE_PRESET_TOOL=parsed")
    else:
        print("CMAKE_PRESET_TOOL=unrun_missing_cmake")
    print("EXTERNAL_CI_GATES=consult_snapshot_evidence")
    print(f"L001_CASES={count}")


if __name__ == "__main__":
    main()
