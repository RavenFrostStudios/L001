#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Capture clean CI inputs/artifacts; validate them without executing fetched code."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import time

import local_suite

ROOT = Path(__file__).resolve().parents[2]
DIRECTORY = "build/clean-gcc-evidence"
COMMANDS = {"configure": ["cmake", "--preset", "debug"],
            "build": ["cmake", "--build", "--preset", "debug"]}
FILES = {"source-before.json", "source-after.json", "configure.log", "build.log",
         "suite/receipt.json", "suite/stdout.log", "suite/stderr.log", "compiler/l001c",
         "build-tools.json", "build-config.json"}
CONFIG_KEYS = ("CMAKE_BUILD_TYPE", "CMAKE_GENERATOR", "CMAKE_CXX_COMPILER", "CMAKE_CXX_FLAGS",
               "CMAKE_CXX_FLAGS_DEBUG", "CMAKE_EXE_LINKER_FLAGS", "CMAKE_EXE_LINKER_FLAGS_DEBUG")
MAX_LOG = 64 * 1024 * 1024


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def write(path, value, *, exclusive=False):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("x" if exclusive else "w", encoding="utf-8") as stream:
        json.dump(value, stream, sort_keys=True, indent=2)
        stream.write("\n")


def git(root, *args):
    process = subprocess.run(["git", *args], cwd=root, capture_output=True, timeout=30,
                             env={**os.environ, "GIT_OPTIONAL_LOCKS": "0"}, check=True)
    return process.stdout


def source_inventory(root):
    revision = git(root, "rev-parse", "HEAD").decode().strip()
    require(re.fullmatch(r"[0-9a-f]{40}", revision), "unsupported committed revision")
    require(not git(root, "status", "--porcelain", "--untracked-files=all"), "dirty CI checkout")
    files = {}
    for row in git(root, "ls-tree", "-rz", "--full-tree", "HEAD").split(b"\0"):
        if not row:
            continue
        header, raw_name = row.split(b"\t", 1)
        mode, kind, blob = header.decode().split()
        name = raw_name.decode("utf-8")
        relative = Path(name)
        require(mode in ("100644", "100755") and kind == "blob" and
                not relative.is_absolute() and ".." not in relative.parts and
                not set(relative.parts) & {".git", ".aws", ".agents", ".codex", "build", "__pycache__"} and
                not any(p.casefold().startswith(("codexbell", ".codexbell", ".env")) for p in relative.parts) and
                not name.startswith("docs/evidence/records/"), "prohibited committed input: " + name)
        path = root / relative
        require(path.is_file() and not any(p.is_symlink() for p in (path, *path.parents)),
                "missing or symlinked committed input")
        data = path.read_bytes()
        require(hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest() == blob,
                "working bytes differ from committed blob: " + name)
        files[name] = {"sha256": hashlib.sha256(data).hexdigest(), "bytes": len(data),
                       "gitBlob": blob, "mode": mode}
    inputs = local_suite.snapshot_inputs(root)
    require(all(name in files and files[name]["sha256"] == digest for name, digest in inputs.items()),
            "required inputs include unpublished or ignored fixtures")
    return {"revision": revision, "files": files, "requiredInputs": inputs,
            "registry": local_suite.load_registry(root)}


def metadata(path, root):
    return {"path": path.relative_to(root).as_posix(), "bytes": path.stat().st_size,
            "sha256": local_suite.sha_file(path)}


def build_tools(root):
    result = {}
    for name in ("cmake", "ninja"):
        path = shutil.which(name)
        require(path, "missing build tool: " + name)
        version = local_suite.probe([path, "--version"], root)
        require(version["exit_status"] == 0 and version["stdout"].strip(), "missing build tool version")
        result[name] = {"path": path, "sha256": local_suite.sha_file(path), **version}
    return result


def validate_tools(tools, names):
    require(isinstance(tools, dict) and set(tools) == set(names), "tool identities missing")
    for name, tool in tools.items():
        require(isinstance(tool, dict), "malformed tool identity")
        require(isinstance(tool.get("path"), str) and tool["path"].startswith("/") and
                tool.get("argv") == [tool["path"], "--version"] and
                type(tool.get("exit_status")) is int and tool["exit_status"] == 0 and
                isinstance(tool.get("stdout"), str) and tool["stdout"].strip() and
                isinstance(tool.get("sha256"), str) and re.fullmatch(r"[0-9a-f]{64}", tool["sha256"]),
                "tool hash/version missing: " + name)


def validate_report(report, directory, expected_source):
    require(isinstance(report, dict) and isinstance(expected_source, dict), "malformed CI report/source")
    require(report.get("version") == 1 and report.get("kind") == "l001-clean-ci-receipt" and
            report.get("status") == "passed", "unpassed or unknown clean CI receipt")
    require(report.get("source") == expected_source, "receipt differs from committed source/registry")
    identity = report.get("ciIdentity", {})
    require(type(identity.get("runId")) is int and identity["runId"] > 0 and
            type(identity.get("runAttempt")) is int and identity["runAttempt"] > 0 and
            identity.get("job") == "linux-gcc-clean-checkout" and
            isinstance(identity.get("repository"), str) and
            re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", identity["repository"]),
            "missing CI run/attempt/repository identity")
    require(read(directory / "source-before.json") == read(directory / "source-after.json") == expected_source,
            "CI inputs changed or were omitted")
    host = report.get("host", {})
    require(host.get("system") == "Linux" and host.get("machine") in ("x86_64", "AMD64"),
            "wrong clean GCC host scope")
    require(report.get("environment") == {"L001_TEST_CC": "gcc", "LC_ALL": "C"},
            "incorrect backend/environment")
    actual = {p.relative_to(directory).as_posix() for p in directory.rglob("*") if p.is_file()}
    require(not any(p.is_symlink() for p in directory.rglob("*")), "symlink in CI artifacts")
    require(actual == FILES | {"report.json"}, "missing or unexpected CI artifact files")
    entries = report.get("artifacts", [])
    require(isinstance(entries, list) and len(entries) == len(FILES) and
            all(isinstance(item, dict) for item in entries) and
            {item.get("path") for item in entries} == FILES, "artifact inventory incomplete/duplicate")
    for item in entries:
        path = directory / item["path"]
        require(not path.is_symlink() and path.is_file() and metadata(path, directory) == item,
                "artifact hash/size mismatch")
    require((directory / "compiler/l001c").read_bytes().startswith(b"\x7fELF"),
            "retained compiler is not a Linux ELF artifact")
    commands = report.get("buildCommands", [])
    require(len(commands) == 2, "build commands omitted")
    for command, (step, argv) in zip(commands, COMMANDS.items()):
        require(command.get("argv") == argv and command.get("step") == step and
                type(command.get("exitStatus")) is int and command["exitStatus"] == 0 and
                command.get("timedOut") is False and type(command.get("elapsedNs")) is int and
                command["elapsedNs"] > 0 and command.get("log") == step + ".log",
                "build command failed, timed out or mismatched")
    receipt = read(directory / "suite/receipt.json")
    require(receipt.get("status") == "passed" and receipt.get("kind") == "l001-full-gcc-suite" and
            receipt.get("version") == 1 and receipt.get("argv") == local_suite.COMMAND and
            receipt.get("root") == receipt.get("cwd") == report.get("executionRoot") and
            receipt.get("registry") == expected_source["registry"] and
            receipt.get("inputs_before") == receipt.get("inputs_after") == expected_source["requiredInputs"],
            "full aggregate omitted or source binding mismatched")
    revision = {"revision": expected_source["revision"], "dirty": False, "available": True}
    require(receipt.get("git_before") == receipt.get("git_after") == revision,
            "aggregate did not run at the clean committed revision")
    require(type(receipt.get("exit_status")) is int and receipt["exit_status"] == 0 and
            receipt.get("timed_out") is False and receipt.get("timeout_seconds") == 2700 and
            type(receipt.get("elapsed_ns")) is int and 0 < receipt["elapsed_ns"] <= 2700 * 10**9,
            "aggregate failed, exceeded timeout or lacks elapsed measurement")
    environment = receipt.get("environment", {})
    require(environment.get("system") == "Linux" and environment.get("machine") == host["machine"] and
            environment.get("variables") == report["environment"] and
            environment.get("compiler_override_removed") is True, "aggregate environment mismatched")
    tools = receipt.get("tools", {})
    validate_tools(tools, local_suite.TOOLS)
    validate_tools(read(directory / "build-tools.json"), ("cmake", "ninja"))
    config = read(directory / "build-config.json")
    require(set(config.get("cache", {})) == set(CONFIG_KEYS) and
            all(isinstance(v, str) and len(v) <= 4096 for v in config["cache"].values()) and
            config["cache"]["CMAKE_BUILD_TYPE"] == "Debug" and
            config["cache"]["CMAKE_GENERATOR"] == "Ninja" and
            config.get("compilerSha256") == tools["c++"]["sha256"],
            "build flags/compiler identity missing or mismatched")
    stdout = local_suite.read_artifact(receipt.get("stdout"), directory / "suite")
    local_suite.read_artifact(receipt.get("stderr"), directory / "suite")
    coverage = local_suite.parse_aggregate(stdout, expected_source["registry"])
    require(receipt.get("coverage") == coverage == report.get("coverage"), "coverage disagrees with raw logs")
    return coverage


def capture(root):
    base = root / DIRECTORY
    require(not base.exists(), "CI capture already exists; preserve earlier attempt")
    require(not (root / "build/debug").exists() and not (root / "build/debug").is_symlink(),
            "preexisting compiler build cannot establish fresh CI construction")
    source = source_inventory(root)
    require(os.environ.get("GITHUB_ACTIONS") == "true" and
            os.environ.get("GITHUB_SHA") == source["revision"] and
            os.environ.get("GITHUB_JOB") == "linux-gcc-clean-checkout", "capture requires matching GitHub CI")
    identity = {"runId": int(os.environ.get("GITHUB_RUN_ID", "0")),
                "runAttempt": int(os.environ.get("GITHUB_RUN_ATTEMPT", "0")),
                "repository": os.environ.get("GITHUB_REPOSITORY", ""),
                "job": os.environ["GITHUB_JOB"]}
    require(identity["runId"] > 0 and identity["runAttempt"] > 0 and
            re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", identity["repository"]), "missing CI identity")
    data = base / "data"
    write(data / "source-before.json", source, exclusive=True)
    write(data / "build-tools.json", build_tools(root), exclusive=True)
    write(base / "state.json", {"status": "prepared", "source": source,
                               "ciIdentity": identity, "buildCommands": []}, exclusive=True)


def build(root, step, argv):
    base = root / DIRECTORY
    state = read(base / "state.json")
    order = list(COMMANDS)
    require(state["status"] == "prepared" and len(state["buildCommands"]) < len(order) and
            step == order[len(state["buildCommands"])] and
            argv == COMMANDS[step], "wrong, duplicate or out-of-order CI command")
    path = base / "data" / (step + ".log")
    started = time.monotonic_ns()
    timeout, status = False, None
    with path.open("xb") as log:
        process = subprocess.Popen(argv, cwd=root, env=local_suite.clean_env(), stdout=log,
                                   stderr=subprocess.STDOUT, start_new_session=True)
        try:
            status = process.wait(timeout=900)
        except (subprocess.TimeoutExpired, KeyboardInterrupt) as exc:
            import signal
            os.killpg(process.pid, signal.SIGKILL)
            status = process.wait()
            timeout = True
    item = {"step": step, "argv": argv, "exitStatus": status, "timedOut": timeout,
            "elapsedNs": time.monotonic_ns() - started, "log": path.name}
    state["buildCommands"].append(item)
    if status != 0 or timeout or path.stat().st_size > MAX_LOG:
        state["status"] = "failed"
    write(base / "state.json", state)
    require(state["status"] == "prepared", "CI build command failed/timed out or log exceeded limit")
    print(path.read_text(encoding="utf-8"), end="")


def suite(root, argv):
    base = root / DIRECTORY
    state = read(base / "state.json")
    require(state["status"] == "prepared" and len(state["buildCommands"]) == 2 and
            argv == local_suite.COMMAND, "CI suite prerequisites or argv invalid")
    receipt = local_suite.run(base / "data/suite", root=root, timeout=2700)
    require(receipt["status"] == "passed", "full GCC aggregate did not pass")
    print((base / "data/suite/stdout.log").read_text(encoding="utf-8"), end="")
    print((base / "data/suite/stderr.log").read_text(encoding="utf-8"), end="", file=sys.stderr)


def finish(root):
    base, data = root / DIRECTORY, root / DIRECTORY / "data"
    state = read(base / "state.json")
    require(state["status"] == "prepared" and len(state["buildCommands"]) == 2, "build did not complete")
    source = source_inventory(root)
    require(source == state["source"], "source changed during CI execution")
    write(data / "source-after.json", source, exclusive=True)
    require(build_tools(root) == read(data / "build-tools.json"), "build tools changed during CI")
    cache = {}
    for line in (root / "build/debug/CMakeCache.txt").read_text().splitlines():
        match = re.fullmatch(r"([^:#]+):[^=]+=(.*)", line)
        if match and match[1] in CONFIG_KEYS:
            require(match[1] not in cache, "duplicate CMake cache key")
            cache[match[1]] = match[2]
    require(set(cache) == set(CONFIG_KEYS), "CMake configuration incomplete")
    write(data / "build-config.json", {"cache": cache,
          "compilerSha256": local_suite.sha_file(Path(cache["CMAKE_CXX_COMPILER"]))}, exclusive=True)
    (data / "compiler").mkdir()
    shutil.copyfile(root / "build/debug/l001c", data / "compiler/l001c")
    report = {"version": 1, "kind": "l001-clean-ci-receipt", "status": "passed", "source": source,
              "ciIdentity": state["ciIdentity"],
              "executionRoot": str(root), "host": {"system": platform.system(), "machine": platform.machine()},
              "environment": dict(local_suite.ENVIRONMENT), "buildCommands": state["buildCommands"],
              "coverage": read(data / "suite/receipt.json")["coverage"],
              "artifacts": [metadata(data / name, data) for name in sorted(FILES)]}
    write(data / "report.json", dict(report, status="failed"), exclusive=True)
    validate_report(report, data, source)
    write(data / "report.json", report)
    print("L001_CI_REPORT_SHA256=" + local_suite.sha_file(data / "report.json"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("capture", "command", "suite", "finish"))
    parser.add_argument("args", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    try:
        if args.action == "command":
            require(len(args.args) >= 3 and args.args[1] == "--", "command requires STEP -- argv")
            build(ROOT, args.args[0], args.args[2:])
        elif args.action == "suite":
            require(args.args == local_suite.COMMAND, "suite requires -- bash tests/all.sh")
            suite(ROOT, args.args)
        else:
            require(not args.args, "unexpected arguments")
            (capture if args.action == "capture" else finish)(ROOT)
        return 0
    except (ValueError, OSError, subprocess.SubprocessError, KeyError, IndexError) as exc:
        print("clean CI receipt: " + str(exc), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
