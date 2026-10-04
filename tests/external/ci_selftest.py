#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline validation probes; never dispatches or fetches GitHub Actions."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from ci_gate import (CIGateError, JOB_NAME, MARKERS, WORKFLOW, local_revision,
                     validate_ci)
from evidence import DEFAULT_MANIFEST, ROOT, read_json, write_json_atomic


REPOSITORY = "example/l001"
REVISION = "a" * 40
RUN_ID = 12345


def fixtures():
    run = {
        "id": RUN_ID, "repository": {"full_name": REPOSITORY},
        "head_sha": REVISION, "event": "workflow_dispatch",
        "path": WORKFLOW + "@main", "status": "completed",
        "conclusion": "success", "run_attempt": 1,
        "html_url": f"https://github.com/{REPOSITORY}/actions/runs/{RUN_ID}",
    }
    names = ("Run actions/checkout@v7", "Install local-suite prerequisites",
             "Record versions", "Build debug compiler", "Run counted GCC suite")
    job = {
        "id": 98765, "name": JOB_NAME, "run_id": RUN_ID,
        "head_sha": REVISION, "status": "completed", "conclusion": "success",
        "html_url": f"https://github.com/{REPOSITORY}/actions/runs/{RUN_ID}/job/98765",
        "steps": [{"name": name, "status": "completed", "conclusion": "success"}
                  for name in names],
    }
    jobs = {"total_count": 1, "jobs": [job]}
    lines = [f"L001_CHECKOUT_SHA={REVISION}"]
    lines.extend(f"{key}=fixture-version-{index}" for index, key in enumerate(MARKERS))
    lines.append("L001_TOTAL_CASES=3157")
    log = "\n".join("2026-09-27T12:00:00.000Z " + line for line in lines)
    return run, jobs, log


class CIGateSelfTests(unittest.TestCase):
    def setUp(self):
        self.run, self.jobs, self.log = fixtures()

    def validate(self):
        return validate_ci(self.run, self.jobs, self.log, REPOSITORY, RUN_ID, REVISION)

    def test_successful_fixture_yields_revision_url_versions_and_count(self):
        summary = self.validate()
        self.assertEqual(summary["revision"], REVISION)
        self.assertEqual(summary["runId"], RUN_ID)
        self.assertEqual(summary["totalCases"], 3157)
        self.assertEqual(len(summary["toolVersions"]), len(MARKERS))
        self.assertEqual(summary["status"], "passed")

    def test_wrong_revision_rejects(self):
        self.run["head_sha"] = "b" * 40
        with self.assertRaisesRegex(CIGateError, "revision mismatch"):
            self.validate()

    def test_wrong_repository_rejects(self):
        self.run["repository"]["full_name"] = "other/repo"
        with self.assertRaisesRegex(CIGateError, "repository mismatch"):
            self.validate()

    def test_wrong_workflow_rejects(self):
        self.run["path"] = ".github/workflows/other.yml@main"
        with self.assertRaisesRegex(CIGateError, "wrong workflow"):
            self.validate()

    def test_failed_run_rejects(self):
        self.run["conclusion"] = "failure"
        with self.assertRaisesRegex(CIGateError, "workflow run did not succeed"):
            self.validate()

    def test_missing_job_rejects(self):
        self.jobs = {"total_count": 0, "jobs": []}
        with self.assertRaisesRegex(CIGateError, "job is missing"):
            self.validate()

    def test_failed_job_rejects(self):
        self.jobs["jobs"][0]["conclusion"] = "failure"
        with self.assertRaisesRegex(CIGateError, "job did not succeed"):
            self.validate()

    def test_skipped_suite_step_rejects(self):
        self.jobs["jobs"][0]["steps"][-1]["conclusion"] = "skipped"
        with self.assertRaisesRegex(CIGateError, "Run counted GCC suite"):
            self.validate()

    def test_zero_case_count_rejects(self):
        self.log = self.log.replace("L001_TOTAL_CASES=3157", "L001_TOTAL_CASES=0")
        with self.assertRaisesRegex(CIGateError, "positive case count"):
            self.validate()

    def test_duplicate_case_count_rejects(self):
        self.log += "\nL001_TOTAL_CASES=3157"
        with self.assertRaisesRegex(CIGateError, "duplicate log marker"):
            self.validate()

    def test_missing_tool_version_rejects(self):
        self.log = self.log.replace("L001_TOOL_CMAKE=fixture-version-0", "missing")
        with self.assertRaisesRegex(CIGateError, "L001_TOOL_CMAKE"):
            self.validate()

    def test_checkout_sha_marker_rejects_mismatch(self):
        self.log = self.log.replace(f"L001_CHECKOUT_SHA={REVISION}",
                                    "L001_CHECKOUT_SHA=" + "b" * 40)
        with self.assertRaisesRegex(CIGateError, "checkout log revision mismatch"):
            self.validate()

    def test_dirty_local_checkout_rejects_before_remote(self):
        with patch("ci_gate.git", side_effect=[REVISION, "?? untracked.txt"]):
            with self.assertRaisesRegex(CIGateError, "dirty"):
                local_revision(ROOT, REPOSITORY)

    def test_remote_mismatch_rejects(self):
        with patch("ci_gate.git", side_effect=[REVISION, "", "git@github.com:other/repo.git"]):
            with self.assertRaisesRegex(CIGateError, "origin does not match"):
                local_revision(ROOT, REPOSITORY)

    def test_matching_git_ssh_remote_accepts(self):
        with patch("ci_gate.git", side_effect=[REVISION, "",
                                               "git@github.com:example/l001.git"]):
            self.assertEqual(local_revision(ROOT, REPOSITORY), REVISION)

    def test_log_marker_parser_accepts_ansi_color(self):
        self.log = self.log.replace("L001_TOOL_CMAKE=fixture-version-0",
                                    "\x1b[32mL001_TOOL_CMAKE=fixture-version-0\x1b[0m")
        self.assertEqual(self.validate()["toolVersions"]["cmake"], "fixture-version-0")

    def test_wrapper_without_credentials_marks_only_temp_gate_failed(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            manifest_path = base / "evidence/gates-v1.json"
            manifest = read_json(DEFAULT_MANIFEST)
            for gate in manifest["gates"]:
                gate["status"] = "unrun"
            write_json_atomic(manifest_path, manifest)
            original = DEFAULT_MANIFEST.read_bytes()
            env = os.environ.copy()
            env.pop("GH_TOKEN", None)
            env.pop("GITHUB_TOKEN", None)
            env.update({"L001_EVIDENCE_MANIFEST": str(manifest_path),
                        "L001_CI_STAGE_ROOT": str(base / "stage")})
            result = subprocess.run(["bash", str(ROOT / "tests/external/verify-ci.sh"),
                                     "clean-gcc"], cwd=ROOT, env=env,
                                    capture_output=True, text=True, timeout=30)
            self.assertNotEqual(result.returncode, 0)
            gate = next(x for x in read_json(manifest_path)["gates"]
                        if x["id"] == "l001-clean-ci")
            record = read_json(manifest_path.parent / gate["recordPath"])
            self.assertEqual(gate["status"], record["status"])
            self.assertEqual(gate["status"], "failed")
            self.assertIn("missing GitHub Actions read credential",
                          record["commands"][0]["stderr"]["preview"])
            self.assertEqual(DEFAULT_MANIFEST.read_bytes(), original)

    def test_workflow_has_clean_revision_and_tool_markers(self):
        import yaml
        workflow = yaml.safe_load((ROOT / WORKFLOW).read_text())
        steps = workflow["jobs"][JOB_NAME]["steps"]
        names = {step.get("name") for step in steps}
        self.assertIn("Run counted GCC suite", names)
        self.assertIn("Record versions", names)
        version_script = next(step["run"] for step in steps
                              if step.get("name") == "Record versions")
        self.assertIn("git status --porcelain --untracked-files=all", version_script)
        self.assertIn("L001_CHECKOUT_SHA", version_script)
        for key in MARKERS:
            self.assertIn(key, version_script)


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(CIGateSelfTests)
    result = unittest.TextTestRunner(stream=sys.stdout, verbosity=1).run(suite)
    if not result.wasSuccessful():
        sys.exit(1)
    print(f"L001_CASES={result.testsRun}")
