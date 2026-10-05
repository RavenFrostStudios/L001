#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Run hidden acceptance outside the adapter workspace (not a security sandbox)."""

import argparse
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import tempfile
import time


OUTPUT_LIMIT = 65536
SOURCE_LIMIT = 65536
BUILD_TIMEOUT = 30
RUN_TIMEOUT = 5


def invoke(arguments, cwd, timeout):
    started = time.monotonic()
    process = subprocess.Popen(arguments, cwd=cwd, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, start_new_session=True)
    timed_out = False
    try:
        stdout, stderr = process.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        timed_out = True
        os.killpg(process.pid, signal.SIGKILL)
        stdout, stderr = process.communicate()
    return {
        "status": process.returncode,
        "timeout": timed_out,
        "wall_ms": round((time.monotonic() - started) * 1000),
        "stdout": stdout[:OUTPUT_LIMIT].decode("utf-8", "replace"),
        "stderr": stderr[:OUTPUT_LIMIT].decode("utf-8", "replace"),
        "output_truncated": len(stdout) > OUTPUT_LIMIT or len(stderr) > OUTPUT_LIMIT,
    }


def stage_sources(workspace, project):
    source_root = workspace / "src"
    if not source_root.is_dir() or source_root.is_symlink():
        raise ValueError("adapter workspace has no ordinary src directory")
    copied = 0
    for source in sorted(source_root.rglob("*")):
        if source.is_symlink():
            raise ValueError("symlink in candidate source tree")
        if source.is_dir():
            continue
        if source.suffix != ".l001" or not source.is_file():
            raise ValueError("candidate source tree contains a non-L001 file")
        if source.stat().st_size > SOURCE_LIMIT:
            raise ValueError("candidate source exceeds size limit")
        destination = project / "src" / source.relative_to(source_root)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, destination)
        copied += 1
        if copied > 20:
            raise ValueError("candidate source tree exceeds file limit")
    if copied == 0:
        raise ValueError("candidate source tree is empty")
    return copied


def run_check(args):
    with tempfile.TemporaryDirectory(prefix="l001-agent-accept-") as directory:
        project = Path(directory)
        files = stage_sources(args.workspace, project)
        entry = project / "src/main.l001"
        if entry.exists():
            raise ValueError("candidate must not supply the hidden entry module")
        shutil.copyfile(args.acceptance, entry)
        (project / "l001.toml").write_text(
            '[project]\nname = "agent_acceptance"\nlanguage = "0.1"\nentry = "src/main.l001"\n'
        )
        if args.task == "file_text_count":
            (project / "good.txt").write_bytes(b"abc\n")
            (project / "bad.txt").write_bytes(b"\xff")
        profiles = []
        for profile in ("debug", "release"):
            output = project / f"accepted-{profile}"
            command = [str(args.compiler), "build", str(project), "-o",
                       str(output), "--cc", os.environ.get("L001_TEST_CC", "gcc")]
            if profile == "release":
                command.append("--release")
            built = invoke(command, project, BUILD_TIMEOUT)
            item = {"profile": profile, "build": built, "run": None}
            if built["status"] != 0 or built["timeout"] or built["output_truncated"]:
                profiles.append(item)
                break
            item["run"] = invoke([str(output)], project, RUN_TIMEOUT)
            profiles.append(item)
            ran = item["run"]
            if ran["status"] != 0 or ran["timeout"] or ran["output_truncated"]:
                break
        passed = (len(profiles) == 2 and all(
            item["build"]["status"] == 0 and item["run"] is not None and
            item["run"]["status"] == 0 and not item["run"]["stdout"] and
            not item["run"]["stderr"] for item in profiles
        ))
        return {"schema_version": 1, "task_id": args.task, "passed": passed,
                "candidate_files": files, "profiles": profiles}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--task", required=True)
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--acceptance", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, required=True)
    args = parser.parse_args()
    try:
        report = run_check(args)
    except (OSError, ValueError) as error:
        report = {"schema_version": 1, "task_id": args.task, "passed": False,
                  "error": str(error), "profiles": []}
    print(json.dumps(report, separators=(",", ":")))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
