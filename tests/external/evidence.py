#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Fail-closed evidence records for gates that the local GCC suite cannot prove."""

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shlex
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[2]
DEFAULT_MANIFEST = ROOT / "docs/evidence/gates-v1.json"
DEFAULT_CATALOG = ROOT / "tests/external/gates-v1.json"
CAPTURE_LIMIT = 8192
ENV_KEYS = ("CI", "CC", "CXX", "CFLAGS", "CXXFLAGS", "LDFLAGS",
            "CMAKE_BUILD_PARALLEL_LEVEL", "L001_TEST_CC", "L001_SOURCE_SNAPSHOT_SHA256")
INPUT_SNAPSHOT_ARTIFACT = "source-inputs-v1.json"


def input_files(root):
    """Capture execution inputs, excluding generated outputs and evidence reports."""
    excluded = {"build", "__pycache__", ".l001-cache", ".git"}
    paths = set()
    for name in ("compiler", "schemas", "tests", "benchmarks", "examples", "docs",
                 ".github", "experiments/seed-compiler"):
        directory = root / name
        if not directory.exists():
            continue
        require(not directory.is_symlink(), "source input directory is a symlink")
        for parent, dirs, files in os.walk(directory, followlinks=False):
            dirs[:] = sorted(item for item in dirs if item not in excluded and
                             Path(parent) / item != root / "docs/evidence")
            for item in dirs:
                require(not (Path(parent) / item).is_symlink(), "source input directory is a symlink")
            for item in files:
                path = Path(parent) / item
                require(not path.is_symlink(), "source input is a symlink")
                if path.is_file():
                    paths.add(path)
    for name in ("CMakeLists.txt", "CMakePresets.json", "README.md", "LICENSE-APACHE",
                 "LICENSE-MIT", "NOTICE", ".gitignore",
                 "RFS_AI_Language_Codex_Astra_Design_v0_1.md", "doc-support-inputs-v1.json",
                 "source-snapshot-v1.json"):
        path = root / name
        if path.is_file():
            require(not path.is_symlink(), "source input is a symlink")
            paths.add(path)
    return {path.relative_to(root).as_posix(): sha256_file(path) for path in sorted(paths)}


class EvidenceError(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise EvidenceError(message)


def read_json(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def write_json_atomic(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile("w", encoding="utf-8", dir=path.parent,
                                     prefix=".evidence-", delete=False) as stream:
        temporary = Path(stream.name)
        json.dump(value, stream, indent=2, sort_keys=True)
        stream.write("\n")
    os.replace(temporary, path)


def sha256_file(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def workspace_file(workspace, name):
    require(isinstance(name, str) and name and not Path(name).is_absolute(),
            "artifact path must be relative")
    workspace = Path(workspace).resolve()
    path = (workspace / name).resolve()
    require(path.is_relative_to(workspace) and path != workspace,
            "artifact path escapes workspace")
    return path


def record_file(manifest_path, gate):
    base = Path(manifest_path).resolve().parent
    name = gate["recordPath"]
    require(isinstance(name, str) and name.startswith("records/"),
            "recordPath must be below records/")
    path = (base / name).resolve()
    require(path.is_relative_to(base) and path != base, "recordPath escapes manifest")
    return path


def validate_plan(plan, known_ids):
    require(plan.get("version") == 1, "unsupported plan version")
    require(plan.get("gateId") in known_ids, "unknown gate id")
    for field in ("tools", "commands", "artifacts"):
        require(isinstance(plan.get(field), list) and plan[field],
                f"plan needs nonempty {field}")
    tool_names = set()
    for tool in plan["tools"]:
        require(isinstance(tool, dict) and isinstance(tool.get("name"), str)
                and tool["name"] and tool["name"] not in tool_names,
                "tool names must be unique and nonempty")
        tool_names.add(tool["name"])
        validate_argv(tool.get("argv"))
    for command in plan["commands"]:
        require(isinstance(command, dict), "command must be an object")
        validate_argv(command.get("argv"))
        timeout = command.get("timeoutSeconds", 900)
        require(type(timeout) is int and 1 <= timeout <= 14400,
                "command timeout must be 1..14400 seconds")
    require(len(plan["artifacts"]) == len(set(plan["artifacts"])),
            "duplicate artifact path")


def validate_argv(argv):
    require(isinstance(argv, list) and argv and
            all(isinstance(arg, str) and arg for arg in argv),
            "commands must be nonempty argv arrays")


def output_metadata(stream):
    stream.seek(0)
    digest = hashlib.sha256()
    preview = bytearray()
    length = 0
    while block := stream.read(65536):
        digest.update(block)
        length += len(block)
        if len(preview) < CAPTURE_LIMIT:
            preview.extend(block[:CAPTURE_LIMIT - len(preview)])
    return {
        "bytes": length,
        "sha256": digest.hexdigest(),
        "preview": preview.decode("utf-8", errors="replace"),
        "truncated": length > CAPTURE_LIMIT,
    }


def invoke(argv, workspace, timeout):
    with tempfile.TemporaryFile() as stdout, tempfile.TemporaryFile() as stderr:
        error = None
        timed_out = False
        try:
            process = subprocess.run(argv, cwd=workspace, stdout=stdout,
                                     stderr=stderr, timeout=timeout, check=False)
            status = process.returncode
        except FileNotFoundError as exc:
            status = 127
            error = f"missing executable: {exc.filename}"
        except subprocess.TimeoutExpired:
            status = 124
            error = f"timeout after {timeout} seconds"
            timed_out = True
        except OSError as exc:
            status = 126
            error = f"cannot execute: {exc}"
        return {
            "argv": argv,
            "cwd": str(workspace),
            "exitStatus": status,
            "timedOut": timed_out,
            "error": error,
            "stdout": output_metadata(stdout),
            "stderr": output_metadata(stderr),
        }


def execute_plan(plan, workspace):
    workspace = Path(workspace).resolve()
    require(workspace.is_dir(), "workspace is missing")
    for name in plan["artifacts"]:
        workspace_file(workspace, name)
    record = {
        "version": 1,
        "gateId": plan["gateId"],
        "status": "failed",
        "recordedAtUtc": datetime.now(timezone.utc).isoformat(),
        "environment": {
            "platform": platform.platform(),
            "machine": platform.machine(),
            "python": platform.python_version(),
            "workspace": str(workspace),
            "variables": {key: os.environ[key] for key in ENV_KEYS if key in os.environ},
        },
        "plannedCommands": [command["argv"] for command in plan["commands"]],
        "plannedArtifacts": plan["artifacts"],
        "toolVersions": [],
        "commands": [],
        "artifacts": [],
        "missingArtifacts": [],
        "preexistingArtifacts": [],
        "exitStatus": 1,
        "reason": None,
    }
    source_root = workspace / "source" if (workspace / "source/compiler").is_dir() else workspace
    if (source_root / "compiler").is_dir():
        require(INPUT_SNAPSHOT_ARTIFACT not in record["plannedArtifacts"],
                "reserved input-snapshot artifact already declared")
        record["plannedArtifacts"] = [*record["plannedArtifacts"], INPUT_SNAPSHOT_ARTIFACT]
        record["inputSnapshot"] = {"sourceRoot": str(source_root),
                                   "before": input_files(source_root), "after": None}
    for tool in plan["tools"]:
        result = invoke(tool["argv"], workspace, 20)
        result["name"] = tool["name"]
        result["version"] = (result["stdout"]["preview"] or
                             result["stderr"]["preview"]).strip()
        record["toolVersions"].append(result)
        if result["exitStatus"] != 0 or not result["version"]:
            record["exitStatus"] = result["exitStatus"] or 1
            record["reason"] = f"tool version unavailable: {tool['name']}"
            return record
    record["preexistingArtifacts"] = [
        name for name in record["plannedArtifacts"]
        if workspace_file(workspace, name).exists()
    ]
    if record["preexistingArtifacts"]:
        record["reason"] = "required artifact existed before gate run"
        return record
    for command in plan["commands"]:
        result = invoke(command["argv"], workspace,
                        command.get("timeoutSeconds", 900))
        record["commands"].append(result)
        if result["exitStatus"] != 0:
            record["exitStatus"] = result["exitStatus"]
            record["reason"] = "command failed"
            return record
    if "inputSnapshot" in record:
        record["inputSnapshot"]["after"] = input_files(source_root)
        write_json_atomic(workspace / INPUT_SNAPSHOT_ARTIFACT, record["inputSnapshot"])
        if record["inputSnapshot"]["before"] != record["inputSnapshot"]["after"]:
            record["reason"] = "source inputs changed during gate execution"
            return record
    for name in record["plannedArtifacts"]:
        path = workspace_file(workspace, name)
        if not path.is_file():
            record["missingArtifacts"].append(name)
            continue
        record["artifacts"].append({
            "path": name, "size": path.stat().st_size, "sha256": sha256_file(path)
        })
    if record["missingArtifacts"]:
        record["reason"] = "required artifact missing"
        return record
    record["status"] = "passed"
    record["exitStatus"] = 0
    return record


def validate_record(record, expected_id, status):
    require(record.get("version") == 1 and record.get("gateId") == expected_id,
            "record identity/version mismatch")
    require(record.get("status") == status and status in ("passed", "failed"),
            "record status mismatch")
    require(isinstance(record.get("recordedAtUtc"), str) and
            record["recordedAtUtc"], "record needs timestamp")
    env = record.get("environment")
    require(isinstance(env, dict) and all(env.get(key) for key in
            ("platform", "machine", "python", "workspace")),
            "record needs environment")
    require(isinstance(record.get("toolVersions"), list) and
            record["toolVersions"], "record needs tool versions")
    require(isinstance(record.get("plannedCommands"), list) and
            record["plannedCommands"], "record needs exact planned commands")
    require(isinstance(record.get("plannedArtifacts"), list) and
            record["plannedArtifacts"], "record needs planned artifacts")
    require(isinstance(record.get("commands"), list), "record needs command outcomes")
    require(isinstance(record.get("artifacts"), list), "record needs artifact outcomes")
    require(type(record.get("exitStatus")) is int, "record needs numeric exit status")
    if status == "failed":
        require(record["exitStatus"] != 0 and isinstance(record.get("reason"), str)
                and record["reason"], "failed gate needs nonzero status and reason")
        return
    require(record["exitStatus"] == 0 and record.get("reason") is None,
            "passed gate cannot have failure status")
    for tool in record["toolVersions"]:
        require(tool.get("exitStatus") == 0 and tool.get("version") and
                isinstance(tool.get("argv"), list),
                "passed gate needs successful tool versions")
    require(len(record["commands"]) == len(record["plannedCommands"]),
            "passed gate omitted a command")
    for command, planned in zip(record["commands"], record["plannedCommands"]):
        require(command.get("argv") == planned and command.get("exitStatus") == 0
                and not command.get("timedOut") and command.get("error") is None,
                "passed gate has failed or changed command")
    expected = record["plannedArtifacts"]
    actual = record["artifacts"]
    require(len(actual) == len(expected) and len(set(expected)) == len(expected),
            "passed gate omitted an artifact")
    require(not record.get("missingArtifacts"), "passed gate has missing artifacts")
    require(not record.get("preexistingArtifacts"),
            "passed gate reused a preexisting artifact")
    for item, name in zip(actual, expected):
        require(item.get("path") == name and type(item.get("size")) is int and
                re.fullmatch(r"[0-9a-f]{64}", item.get("sha256", "")),
                "artifact metadata invalid")
        path = workspace_file(env["workspace"], name)
        require(path.is_file() and path.stat().st_size == item["size"] and
                sha256_file(path) == item["sha256"],
                f"artifact absent or changed: {name}")
    if "inputSnapshot" in record:
        captured = record["inputSnapshot"]
        workspace = Path(env["workspace"]).resolve()
        source_root = Path(captured["sourceRoot"]).resolve()
        require(source_root == workspace or source_root == workspace / "source",
                "input snapshot root escapes gate workspace")
        require(captured["before"] and captured["before"] == captured["after"] == input_files(source_root),
                "execution-time source inputs changed")
        require(INPUT_SNAPSHOT_ARTIFACT in expected and
                read_json(workspace / INPUT_SNAPSHOT_ARTIFACT) == captured,
                "execution input artifact is missing or inconsistent")


def validate_manifest(manifest, manifest_path, catalog_path=None):
    catalog = read_json(catalog_path or DEFAULT_CATALOG)
    require(catalog.get("version") == 1, "unsupported gate catalog version")
    definitions = catalog.get("gates")
    require(isinstance(definitions, list) and definitions, "gate catalog needs definitions")
    verifiers = {item["id"]: item for item in definitions}
    require(len(verifiers) == len(definitions), "duplicate catalog gate id")
    require(manifest.get("version") == 1, "unsupported manifest version")
    gates = manifest.get("gates")
    require(isinstance(gates, list), "manifest needs gates")
    by_id = {gate["id"]: gate for gate in gates}
    require(len(by_id) == len(gates), "duplicate gate id")
    require(set(by_id) == set(verifiers), "external verifier/manifest mismatch")
    for gate in gates:
        gate_id = gate["id"]
        require(gate.get("status") in ("unrun", "failed", "passed"),
                f"invalid gate status: {gate_id}")
        definition = verifiers[gate_id]
        command = definition["verifierCommand"]
        require(gate.get("verifierCommand") == command,
                f"verifier command mismatch: {gate_id}")
        words = shlex.split(command)
        require(len(words) >= 2 and words[0] == "bash" and
                words[1].startswith("tests/external/") and words[1].endswith(".sh"),
                f"external verifier needs documented script path: {gate_id}")
        require(gate.get("createdBy") == definition["createdBy"],
                f"verifier ownership mismatch: {gate_id}")
        path = record_file(manifest_path, gate)
        if gate["status"] == "unrun":
            require(not path.exists(), f"unrun gate has an evidence record: {gate_id}")
        else:
            require(path.is_file(), f"missing gate evidence: {gate_id}")
            validate_record(read_json(path), gate_id, gate["status"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("run", "validate"))
    parser.add_argument("--manifest", type=Path, default=DEFAULT_MANIFEST)
    parser.add_argument("--plan", type=Path)
    parser.add_argument("--workspace", type=Path)
    parser.add_argument("--require-passed")
    args = parser.parse_args()
    try:
        manifest = read_json(args.manifest)
        validate_manifest(manifest, args.manifest)
        if args.action == "validate":
            if args.require_passed:
                gate = next((item for item in manifest["gates"]
                             if item["id"] == args.require_passed), None)
                require(gate is not None and gate["status"] == "passed",
                        "required gate is not passed")
            print("EVIDENCE_MANIFEST=valid")
            return 0
        require(args.plan is not None and args.workspace is not None,
                "run needs --plan and --workspace")
        plan = read_json(args.plan)
        validate_plan(plan, {gate["id"] for gate in manifest["gates"]})
        record = execute_plan(plan, args.workspace)
        gate = next(item for item in manifest["gates"] if item["id"] == plan["gateId"])
        write_json_atomic(record_file(args.manifest, gate), record)
        gate["status"] = record["status"]
        write_json_atomic(args.manifest, manifest)
        validate_manifest(manifest, args.manifest)
        print(f"EVIDENCE_GATE={plan['gateId']}:{record['status']}")
        return 0 if record["status"] == "passed" else 1
    except (EvidenceError, OSError, ValueError, KeyError, TypeError) as exc:
        print(f"external evidence error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
