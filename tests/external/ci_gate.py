#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Fetch and validate a real GitHub Actions clean-checkout GCC run."""

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import zipfile
from urllib.error import HTTPError, URLError
from urllib.parse import urlparse
from urllib.request import HTTPRedirectHandler, Request, build_opener, urlopen

import ci_receipt
import local_suite


WORKFLOW = ".github/workflows/external-gates.yml"
JOB_NAME = "linux-gcc-clean-checkout"
ARTIFACT_NAME = "l001-clean-gcc"
MAX_API_BYTES = 20 * 1024 * 1024
MARKERS = ("L001_TOOL_CMAKE", "L001_TOOL_NINJA", "L001_TOOL_GCC",
           "L001_TOOL_GXX", "L001_TOOL_PYTHON", "L001_TOOL_PYYAML")


class CIGateError(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise CIGateError(message)


def git(root, *args):
    result = subprocess.run(["git", "-C", str(root), *args], capture_output=True,
                            text=True, timeout=15, check=False)
    require(result.returncode == 0, f"git {' '.join(args)} failed")
    return result.stdout.strip()


def parse_github_remote(value):
    match = re.fullmatch(r"(?:https://github\.com/|git@github\.com:|ssh://git@github\.com/)"
                         r"([A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+?)(?:\.git)?/?", value)
    require(match is not None, "origin is not a supported GitHub remote")
    return match.group(1).removesuffix(".git")


def local_revision(root, repository):
    revision = git(root, "rev-parse", "HEAD")
    require(re.fullmatch(r"[0-9a-f]{40}", revision) is not None,
            "local HEAD is not a committed revision")
    require(not git(root, "status", "--porcelain", "--untracked-files=all"),
            "local worktree is dirty; a local run cannot prove clean checkout")
    remote = parse_github_remote(git(root, "remote", "get-url", "origin"))
    require(remote.casefold() == repository.casefold(),
            "origin does not match requested repository")
    return revision


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, request, file_pointer, code, message, headers, url):
        return None


def read_limited(response):
    data = response.read(MAX_API_BYTES + 1)
    require(len(data) <= MAX_API_BYTES, "CI response exceeds size limit")
    return data


def api_request(url, token):
    headers = {
        "Accept": "application/vnd.github+json",
        "Authorization": f"Bearer {token}",
        "X-GitHub-Api-Version": "2026-03-10",
        "User-Agent": "l001-clean-ci-evidence",
    }
    return Request(url, headers=headers)


def api_json(url, token):
    try:
        with build_opener(NoRedirect()).open(api_request(url, token), timeout=30) as response:
            require(response.status == 200, f"GitHub API returned {response.status}")
            value = json.loads(read_limited(response))
            require(isinstance(value, dict), "GitHub API did not return an object")
            return value
    except HTTPError as exc:
        raise CIGateError(f"GitHub API returned HTTP {exc.code}") from exc
    except URLError as exc:
        raise CIGateError(f"GitHub API unavailable: {exc.reason}") from exc


def job_log(url, token):
    try:
        build = build_opener(NoRedirect())
        try:
            with build.open(api_request(url, token), timeout=30) as response:
                raise CIGateError(f"job-log endpoint returned {response.status}, not a redirect")
        except HTTPError as exc:
            require(exc.code == 302, f"job-log endpoint returned HTTP {exc.code}")
            location = exc.headers.get("Location", "")
        parsed = urlparse(location)
        require(parsed.scheme == "https" and parsed.netloc,
                "job-log redirect is not HTTPS")
        # The signed log URL receives no GitHub token header.
        with urlopen(Request(location, headers={"User-Agent": "l001-clean-ci-evidence"}),
                     timeout=30) as response:
            return read_limited(response)
    except HTTPError as exc:
        raise CIGateError(f"job-log download returned HTTP {exc.code}") from exc
    except URLError as exc:
        raise CIGateError(f"job-log download unavailable: {exc.reason}") from exc


def log_markers(log_text):
    values = {}
    for line in log_text.splitlines():
        line = re.sub(r"\x1b\[[0-9;]*m", "", line)
        line = re.sub(r"^\d{4}-\d\d-\d\dT\S+\s+", "", line).strip()
        for key in ("L001_CHECKOUT_SHA", "L001_TOTAL_CASES", "L001_CI_REPORT_SHA256", *MARKERS):
            if line.startswith(key + "="):
                values.setdefault(key, []).append(line[len(key) + 1:])
    return values


def validate_ci(run, jobs, log_text, repository, run_id, revision, expected_registry=None):
    require(run.get("id") == run_id, "workflow run ID mismatch")
    require(run.get("repository", {}).get("full_name", "").casefold() ==
            repository.casefold(), "workflow repository mismatch")
    require(run.get("head_sha") == revision, "workflow revision mismatch")
    require(run.get("event") == "workflow_dispatch", "run was not manually dispatched")
    require(run.get("path", "").split("@", 1)[0] == WORKFLOW,
            "wrong workflow path")
    require(run.get("status") == "completed" and run.get("conclusion") == "success",
            "workflow run did not succeed")
    require(type(run.get("run_attempt")) is int and run["run_attempt"] >= 1,
            "workflow attempt is missing")
    expected_url = f"https://github.com/{repository}/actions/runs/{run_id}"
    require(run.get("html_url", "").casefold() == expected_url.casefold(),
            "workflow URL mismatch")
    require(isinstance(jobs.get("jobs"), list) and
            jobs.get("total_count") == len(jobs["jobs"]),
            "job list is missing or incomplete")
    matching = [job for job in jobs["jobs"] if job.get("name") == JOB_NAME]
    require(len(matching) == 1, "clean-checkout GCC job is missing or duplicated")
    job = matching[0]
    require(job.get("status") == "completed" and job.get("conclusion") == "success",
            "clean-checkout GCC job did not succeed")
    require(job.get("run_id") == run_id and job.get("head_sha") == revision,
            "job revision/run mismatch")
    require(type(job.get("id")) is int and job["id"] > 0,
            "job ID is missing")
    steps = job.get("steps")
    require(isinstance(steps, list), "job steps are missing")
    successful = [step.get("name", "") for step in steps
                  if step.get("status") == "completed" and
                  step.get("conclusion") == "success"]
    require(any("actions/checkout@" in name for name in successful),
            "checkout step did not succeed")
    for name in ("Install local-suite prerequisites", "Record versions",
                 "Capture committed source", "Build debug compiler", "Run counted GCC suite",
                 "Finalize clean GCC receipt", "Retain clean GCC artifacts"):
        require(name in successful, f"required CI step did not succeed: {name}")
    markers = log_markers(log_text)
    for key in ("L001_CHECKOUT_SHA", "L001_TOTAL_CASES", *MARKERS):
        require(len(markers.get(key, [])) == 1, f"missing or duplicate log marker: {key}")
    require(markers["L001_CHECKOUT_SHA"][0] == revision,
            "checkout log revision mismatch")
    count_text = markers["L001_TOTAL_CASES"][0]
    require(re.fullmatch(r"[1-9][0-9]*", count_text) is not None,
            "aggregate did not report a positive case count")
    versions = {key.removeprefix("L001_TOOL_").lower(): markers[key][0]
                for key in MARKERS}
    require(all(value and "%s" not in value for value in versions.values()),
            "tool version log is incomplete")
    require(isinstance(expected_registry, list) and expected_registry and
            len(set(expected_registry)) == len(expected_registry), "missing committed suite registry")
    cleaned = "\n".join(re.sub(r"^\d{4}-\d\d-\d\dT\S+\s+", "",
                        re.sub(r"\x1b\[[0-9;]*m", "", line)) for line in log_text.splitlines())
    try:
        coverage = local_suite.parse_aggregate(cleaned, expected_registry)
    except ValueError as exc:
        raise CIGateError("incomplete or inconsistent CI suite coverage: " + str(exc)) from exc
    require(coverage["total_cases"] == int(count_text), "CI total disagrees with suite counts")
    require("ubuntu-24.04" in job.get("labels", []), "wrong clean GCC runner scope")
    hashes = markers.get("L001_CI_REPORT_SHA256", [])
    require(len(hashes) == 1 and re.fullmatch(r"[0-9a-f]{64}", hashes[0]),
            "missing or duplicate authenticated receipt hash")
    return {
        "schemaVersion": 1,
        "repository": repository,
        "revision": revision,
        "workflow": WORKFLOW,
        "runId": run_id,
        "runAttempt": run["run_attempt"],
        "runUrl": run["html_url"],
        "jobId": job["id"],
        "jobUrl": job.get("html_url"),
        "totalCases": int(count_text),
        "toolVersions": versions,
        "coverage": coverage,
        "reportSha256": hashes[0],
        "status": "passed",
    }


def fetch(workspace, source_root):
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    require(token, "missing GitHub Actions read credential")
    repository = os.environ.get("L001_CI_REPOSITORY", "")
    require(re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", repository) is not None,
            "L001_CI_REPOSITORY must be owner/repo")
    run_text = os.environ.get("L001_CI_RUN_ID", "")
    require(re.fullmatch(r"[1-9][0-9]*", run_text) is not None,
            "L001_CI_RUN_ID must be a positive run ID")
    run_id = int(run_text)
    revision = local_revision(source_root, repository)
    expected_source = ci_receipt.source_inventory(source_root)
    require(expected_source["revision"] == revision, "local source revision changed")
    repository_url = f"https://api.github.com/repos/{repository}"
    visibility = api_json(repository_url, token)
    require(visibility.get("private") is True, "repository must remain private")
    (workspace / "repository.json").write_text(json.dumps(visibility, indent=2) + "\n")
    base = f"https://api.github.com/repos/{repository}/actions"
    run = api_json(f"{base}/runs/{run_id}", token)
    (workspace / "run.json").write_text(json.dumps(run, indent=2) + "\n",
                                         encoding="utf-8")
    attempt = run.get("run_attempt")
    require(type(attempt) is int and attempt >= 1, "run attempt is missing")
    jobs = api_json(f"{base}/runs/{run_id}/attempts/{attempt}/jobs?per_page=100", token)
    (workspace / "jobs.json").write_text(json.dumps(jobs, indent=2) + "\n",
                                          encoding="utf-8")
    matching = [job for job in jobs.get("jobs", []) if job.get("name") == JOB_NAME]
    require(len(matching) == 1 and type(matching[0].get("id")) is int,
            "clean-checkout GCC job is missing or duplicated")
    raw_log = job_log(f"{base}/jobs/{matching[0]['id']}/logs", token)
    (workspace / "job.log").write_bytes(raw_log)
    summary = validate_ci(run, jobs, raw_log.decode("utf-8", errors="replace"),
                          repository, run_id, revision, expected_source["registry"])
    artifacts = api_json(f"{base}/runs/{run_id}/artifacts?per_page=100", token)
    (workspace / "artifacts.json").write_text(json.dumps(artifacts, indent=2) + "\n")
    require(isinstance(artifacts.get("artifacts"), list) and
            artifacts.get("total_count") == len(artifacts["artifacts"]), "incomplete artifact listing")
    matching = [item for item in artifacts["artifacts"] if item.get("name") == ARTIFACT_NAME]
    require(len(matching) == 1, "clean GCC artifact missing or duplicated")
    artifact = matching[0]
    require(artifact.get("expired") is False and type(artifact.get("id")) is int and artifact["id"] > 0 and
            artifact.get("workflow_run", {}).get("id") == run_id and
            artifact["workflow_run"].get("head_sha") == revision, "artifact expired or wrong revision/run")
    # Reuse the existing bounded, token-safe archive transport. No Windows run
    # or scope is inferred from this transport helper.
    from windows_gate import download_archive, extract_archive
    archive = workspace / "clean-gcc.zip"
    download_archive(f"{repository_url}/actions/artifacts/{artifact['id']}/zip", token, archive)
    data = workspace / "receipt"
    extract_archive(archive, data)
    require(local_suite.sha_file(data / "report.json") == summary["reportSha256"],
            "receipt differs from authenticated job log")
    report = ci_receipt.read(data / "report.json")
    require(report.get("ciIdentity") == {"repository": repository, "runId": run_id,
            "runAttempt": attempt, "job": JOB_NAME}, "receipt CI attempt identity mismatch")
    coverage = ci_receipt.validate_report(report, data, expected_source)
    require(coverage == summary["coverage"], "artifact and authenticated log coverage disagree")
    tools = ci_receipt.read(data / "build-tools.json")
    tools.update(ci_receipt.read(data / "suite/receipt.json")["tools"])
    for name, marker in (("cmake", "cmake"), ("ninja", "ninja"), ("gcc", "gcc"), ("python3", "python")):
        require(tools[name]["stdout"].splitlines()[0] == summary["toolVersions"][marker],
                "artifact tool version differs from authenticated log")
    require(ci_receipt.source_inventory(source_root) == expected_source, "verification source changed")
    visibility = api_json(repository_url, token)
    require(visibility.get("private") is True, "repository privacy changed")
    (workspace / "repository-after.json").write_text(json.dumps(visibility, indent=2) + "\n")
    (workspace / "summary.json").write_text(json.dumps(summary, indent=2) + "\n",
                                             encoding="utf-8")
    print(f"CI_RUN={summary['runUrl']}")
    print(f"L001_TOTAL_CASES={summary['totalCases']}")


def prepare(workspace, source_root):
    workspace.mkdir(parents=True, exist_ok=True)
    plan = {
        "version": 1,
        "gateId": "l001-clean-ci",
        "tools": [
            {"name": "Git", "argv": ["git", "--version"]},
            {"name": "Python", "argv": ["python3", "--version"]},
        ],
        "commands": [{
            "argv": [sys.executable, str(Path(__file__).resolve()), "fetch",
                     "--workspace", str(workspace), "--source-root", str(source_root)],
            "timeoutSeconds": 900,
        }],
        "artifacts": ["repository.json", "repository-after.json", "run.json", "jobs.json", "job.log",
                      "artifacts.json", "clean-gcc.zip", "receipt/report.json", "summary.json"],
    }
    path = workspace / "plan.json"
    path.write_text(json.dumps(plan, indent=2) + "\n", encoding="utf-8")
    print(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("prepare", "fetch"))
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--source-root", type=Path, required=True)
    args = parser.parse_args()
    try:
        workspace = args.workspace.resolve()
        source_root = args.source_root.resolve()
        require(source_root.is_dir() and workspace.is_dir(),
                "source or evidence workspace is missing")
        if args.action == "prepare":
            prepare(workspace, source_root)
        else:
            fetch(workspace, source_root)
        return 0
    except (CIGateError, OSError, ValueError, KeyError, subprocess.TimeoutExpired, zipfile.BadZipFile) as exc:
        print(f"clean CI gate: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
