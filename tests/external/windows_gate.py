#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Verify authentic private GitHub Windows CI and its hashed native matrix artifacts."""

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import sys
from urllib.error import HTTPError
from urllib.parse import urlparse
from urllib.request import Request, build_opener, urlopen
import zipfile

from ci_gate import (CIGateError, NoRedirect, WORKFLOW, api_json, api_request,
                     job_log, local_revision, require)
from windows_matrix import expected_cases, validate_report


JOB_NAME = "windows-compile-probe"
ARTIFACT_NAME = "l001-windows-matrix"
LIMIT = 512 * 1024 * 1024


def markers(log):
    result = {}
    for line in log.splitlines():
        line = re.sub(r"\x1b\[[0-9;]*m", "", line)
        line = re.sub(r"^\d{4}-\d\d-\d\dT\S+\s+", "", line).strip()
        if re.match(r"^L001_WINDOWS_[A-Z0-9_]+=", line):
            key, value = line.split("=", 1)
            result.setdefault(key, []).append(value)
    return result


def validate_windows_ci(run, jobs, log, report, artifact_root, repository, run_id, revision):
    require(run.get("id") == run_id and run.get("head_sha") == revision,
            "Windows run/revision mismatch")
    require(run.get("repository", {}).get("full_name", "").casefold() == repository.casefold(),
            "Windows repository mismatch")
    require(run.get("event") == "workflow_dispatch" and
            run.get("path", "").split("@", 1)[0] == WORKFLOW, "wrong Windows workflow")
    require(run.get("status") == "completed" and run.get("conclusion") == "success",
            "Windows workflow is absent, unfinished or failed")
    require(run.get("html_url", "").casefold() ==
            f"https://github.com/{repository}/actions/runs/{run_id}".casefold(), "wrong run URL")
    require(type(run.get("run_attempt")) is int and run["run_attempt"] > 0, "missing run attempt")
    require(jobs.get("total_count") == len(jobs.get("jobs", [])), "incomplete job list")
    matching = [job for job in jobs.get("jobs", []) if job.get("name") == JOB_NAME]
    require(len(matching) == 1, "Windows job is missing or duplicated")
    job = matching[0]
    require(job.get("status") == "completed" and job.get("conclusion") == "success",
            "Windows job failed or was skipped")
    require(job.get("head_sha") == revision and job.get("run_id") == run_id,
            "Windows job revision mismatch")
    require("windows-2022" in job.get("labels", []), "wrong Windows runner scope")
    successful = {step.get("name") for step in job.get("steps", [])
                  if step.get("status") == "completed" and step.get("conclusion") == "success"}
    require(any("actions/checkout@" in name for name in successful if isinstance(name, str)),
            "Windows checkout did not succeed")
    for name in ("Record Windows build tools", "Build compiler and run counted generated-program matrix",
                 "Run native Windows debug/release acceptance matrix", "Retain Windows matrix artifacts"):
        require(name in successful, f"Windows required step failed: {name}")
    values = markers(log)
    for key in ("L001_WINDOWS_REPORT_SHA256", "L001_WINDOWS_TOTAL_CASES",
                "L001_WINDOWS_REVISION", "L001_WINDOWS_NATIVE_HOST"):
        require(len(values.get(key, [])) == 1, f"missing or duplicate Windows marker: {key}")
    require(values["L001_WINDOWS_NATIVE_HOST"][0] in ("Windows:AMD64:win32", "Windows:x86_64:win32"),
            "WSL/Linux or wrong native host")
    require(values["L001_WINDOWS_REVISION"][0] == revision == report.get("revision"),
            "report/checkout revision mismatch")
    require(report.get("cleanCheckout") is True, "dirty local matrix is not CI proof")
    require(values["L001_WINDOWS_TOTAL_CASES"][0] == str(len(expected_cases())),
            "zero, omitted or incorrect Windows case count")
    report_path = artifact_root / "report.json"
    require(report_path.is_file() and hashlib.sha256(report_path.read_bytes()).hexdigest() ==
            values["L001_WINDOWS_REPORT_SHA256"][0], "report is absent or differs from authenticated log")
    validate_report(report, artifact_root)
    return {"schemaVersion": 1, "status": "passed", "repository": repository,
            "revision": revision, "runId": run_id, "runAttempt": run["run_attempt"],
            "runUrl": run["html_url"], "jobId": job["id"], "jobUrl": job.get("html_url"),
            "scope": "Windows Server 2022 x64 / MSVC C17, debug and release",
            "ownerDecision": report["ownerDecision"], "host": report["host"],
            "toolVersions": report["tools"], "totalCases": report["totalCases"],
            "familyCounts": report["familyCounts"]}


def download_archive(url, token, destination):
    try:
        with build_opener(NoRedirect()).open(api_request(url, token), timeout=30) as response:
            raise CIGateError(f"artifact API returned {response.status}, not a redirect")
    except HTTPError as exc:
        require(exc.code == 302, f"artifact API returned HTTP {exc.code}")
        location = exc.headers.get("Location", "")
    parsed = urlparse(location)
    require(parsed.scheme == "https" and parsed.netloc, "unsafe artifact redirect")
    # Signed storage URLs never receive the GitHub credential header.
    with urlopen(Request(location, headers={"User-Agent": "l001-windows-evidence"}), timeout=60) as response:
        size = 0
        with destination.open("xb") as output:
            while chunk := response.read(1024 * 1024):
                size += len(chunk)
                require(size <= LIMIT, "artifact archive exceeds limit")
                output.write(chunk)


def extract_archive(archive, root):
    root.mkdir(exist_ok=False)
    with zipfile.ZipFile(archive) as zipped:
        files = zipped.infolist()
        require(sum(item.file_size for item in files) <= LIMIT and len(files) <= 10000,
                "expanded artifact exceeds limits")
        names = set()
        for item in files:
            path = PurePosixPath(item.filename)
            require(path.parts and not path.is_absolute() and ".." not in path.parts
                    and "\\" not in item.filename and ":" not in item.filename
                    and item.filename not in names
                    and (item.external_attr >> 16) & 0o170000 != 0o120000,
                    "unsafe or duplicate artifact entry")
            names.add(item.filename)
            destination = root.joinpath(*path.parts)
            if item.is_dir():
                destination.mkdir(parents=True, exist_ok=True)
            else:
                destination.parent.mkdir(parents=True, exist_ok=True)
                with zipped.open(item) as source, destination.open("xb") as output:
                    shutil.copyfileobj(source, output)


def fetch(workspace, source_root):
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    require(token, "missing GitHub Actions read credential")
    repository = os.environ.get("L001_CI_REPOSITORY", "")
    require(re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", repository), "missing owner/repo")
    run_text = os.environ.get("L001_CI_RUN_ID", "")
    require(re.fullmatch(r"[1-9][0-9]*", run_text), "missing positive run ID")
    revision = local_revision(source_root, repository)
    base = f"https://api.github.com/repos/{repository}"
    visibility = api_json(base, token)
    require(visibility.get("private") is True, "repository must remain private")
    run_id = int(run_text)
    run = api_json(f"{base}/actions/runs/{run_id}", token)
    (workspace / "run.json").write_text(json.dumps(run, indent=2) + "\n")
    attempt = run.get("run_attempt")
    require(type(attempt) is int and attempt > 0, "missing run attempt")
    jobs = api_json(f"{base}/actions/runs/{run_id}/attempts/{attempt}/jobs?per_page=100", token)
    (workspace / "jobs.json").write_text(json.dumps(jobs, indent=2) + "\n")
    matching = [job for job in jobs.get("jobs", []) if job.get("name") == JOB_NAME]
    require(len(matching) == 1 and type(matching[0].get("id")) is int, "missing Windows job")
    log = job_log(f"{base}/actions/jobs/{matching[0]['id']}/logs", token)
    (workspace / "job.log").write_bytes(log)
    require(run.get("conclusion") == "success", "workflow failed; authentic logs retained")
    artifacts = api_json(f"{base}/actions/runs/{run_id}/artifacts?per_page=100", token)
    (workspace / "artifacts.json").write_text(json.dumps(artifacts, indent=2) + "\n")
    matching = [artifact for artifact in artifacts.get("artifacts", [])
                if artifact.get("name") == ARTIFACT_NAME and artifact.get("expired") is False]
    require(len(matching) == 1, "Windows matrix artifact absent or expired")
    artifact = matching[0]
    require(artifact.get("workflow_run", {}).get("head_sha") == revision
            and artifact.get("workflow_run", {}).get("id") == run_id, "artifact revision mismatch")
    archive = workspace / "windows-matrix.zip"
    download_archive(f"{base}/actions/artifacts/{artifact['id']}/zip", token, archive)
    root = workspace / "matrix"
    extract_archive(archive, root)
    report = json.loads((root / "report.json").read_text(encoding="utf-8"))
    summary = validate_windows_ci(run, jobs, log.decode("utf-8", errors="replace"), report,
                                  root, repository, run_id, revision)
    (workspace / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(f"WINDOWS_CI_RUN={summary['runUrl']}")
    print(f"L001_WINDOWS_TOTAL_CASES={summary['totalCases']}")


def prepare(workspace, source_root):
    plan = {"version": 1, "gateId": "l001-windows-scope",
            "tools": [{"name": "Git", "argv": ["git", "--version"]},
                      {"name": "Python", "argv": ["python3", "--version"]}],
            "commands": [{"argv": [sys.executable, str(Path(__file__).resolve()), "fetch",
                                     "--workspace", str(workspace), "--source-root", str(source_root)],
                          "timeoutSeconds": 900}],
            "artifacts": ["run.json", "jobs.json", "job.log", "artifacts.json",
                          "windows-matrix.zip", "matrix/report.json", "summary.json"]}
    path = workspace / "plan.json"
    path.write_text(json.dumps(plan, indent=2) + "\n")
    print(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("prepare", "fetch"))
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--source-root", type=Path, required=True)
    args = parser.parse_args()
    try:
        workspace = args.workspace.resolve()
        source = args.source_root.resolve()
        require(workspace.is_dir() and source.is_dir(), "missing source/workspace")
        (prepare if args.action == "prepare" else fetch)(workspace, source)
        return 0
    except (CIGateError, ValueError, OSError, subprocess.TimeoutExpired, zipfile.BadZipFile) as exc:
        print(f"Windows CI gate: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
