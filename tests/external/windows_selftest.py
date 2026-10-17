#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline rejection probes; fixtures never establish real Windows evidence."""

from collections import Counter
import copy
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile

from ci_gate import CIGateError, WORKFLOW
from evidence import DEFAULT_MANIFEST, ROOT, read_json, write_json_atomic
from windows_gate import JOB_NAME, extract_archive, validate_windows_ci
from windows_matrix import expected_cases, validate_report


REVISION = "a" * 40
REPOSITORY = "example/l001"
RUN_ID = 123


def fixture(root):
    artifacts = []
    for mode in ("debug", "release"):
        path = root / f"compiler-{mode}.exe"
        path.write_bytes(b"offline fixture, not a Windows executable")
        artifacts.append({"path": path.name, "size": path.stat().st_size,
                          "sha256": hashlib.sha256(path.read_bytes()).hexdigest()})
    commands = []
    cases = []
    for (mode, name), family in expected_cases().items():
        index = len(commands)
        commands.append({"argv": [f"C:\\fixture\\compiler-{mode}.exe", "check", name],
                         "exitStatus": 0, "expectedStatus": 0, "elapsedSeconds": 0.01})
        if name == "all_scalars":
            commands.append({"argv": [f"C:\\fixture\\all_scalars-{mode}.exe"],
                             "exitStatus": 0, "expectedStatus": 0, "elapsedSeconds": 0.01})
        cases.append({"id": name, "family": family, "mode": mode, "status": "passed",
                      "commandIndices": list(range(index, len(commands)))})
    report = {"schemaVersion": 1, "status": "passed", "revision": REVISION,
              "ownerDecision": "Windows support required", "cleanCheckout": True,
              "host": {"system": "Windows", "pythonPlatform": "win32",
                       "machine": "AMD64", "pointerBits": 64},
              "tools": {name: "fixture-version" for name in ("cmake", "ninja", "msvc", "python")},
              "cases": cases, "commands": commands, "artifacts": artifacts,
              "totalCases": len(cases),
              "familyCounts": dict(Counter(f"{c['mode']}:{c['family']}" for c in cases))}
    report["tools"]["msvc"] = "Microsoft (R) C/C++ Optimizing Compiler Version 19.40.12345 for x64"
    run = {"id": RUN_ID, "head_sha": REVISION, "repository": {"full_name": REPOSITORY},
           "event": "workflow_dispatch", "path": WORKFLOW, "status": "completed",
           "conclusion": "success", "run_attempt": 1,
           "html_url": f"https://github.com/{REPOSITORY}/actions/runs/{RUN_ID}"}
    names = ["Run actions/checkout@v7", "Record Windows build tools",
             "Build compiler and run counted generated-program matrix",
             "Run native Windows debug/release acceptance matrix", "Retain Windows matrix artifacts"]
    jobs = {"total_count": 1, "jobs": [{"id": 456, "name": JOB_NAME, "run_id": RUN_ID,
              "head_sha": REVISION, "status": "completed", "conclusion": "success",
              "labels": ["windows-2022"],
              "steps": [{"name": name, "status": "completed", "conclusion": "success"} for name in names]}]}
    return report, run, jobs


class WindowsSelfTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.report, self.run, self.jobs = fixture(self.root)

    def log(self):
        path = self.root / "report.json"
        path.write_text(json.dumps(self.report))
        return (f"L001_WINDOWS_REPORT_SHA256={hashlib.sha256(path.read_bytes()).hexdigest()}\n"
                f"L001_WINDOWS_TOTAL_CASES={len(expected_cases())}\n"
                f"L001_WINDOWS_REVISION={REVISION}\n"
                "L001_WINDOWS_NATIVE_HOST=Windows:AMD64:win32\n")

    def validate(self, log=None):
        return validate_windows_ci(self.run, self.jobs, log if log is not None else self.log(),
                                   self.report, self.root, REPOSITORY, RUN_ID, REVISION)

    def test_fixture_validation_is_not_external_evidence(self):
        result = self.validate()
        self.assertEqual(result["totalCases"], len(expected_cases()))
        self.assertEqual(result["ownerDecision"], "Windows support required")

    def test_linux_and_wsl_report_reject(self):
        self.report["host"].update(system="Linux", pythonPlatform="linux")
        with self.assertRaisesRegex(ValueError, "native Windows"):
            self.validate()

    def test_missing_or_failed_tool_rejects(self):
        self.report["tools"].pop("msvc")
        with self.assertRaisesRegex(ValueError, "tool versions"):
            self.validate()

    def test_missing_artifact_rejects(self):
        (self.root / "compiler-debug.exe").unlink()
        with self.assertRaisesRegex(ValueError, "absent or changed"):
            self.validate()

    def test_help_heading_is_not_a_compiler_version(self):
        self.report["tools"]["msvc"] = "C/C++ COMPILER OPTIONS"
        with self.assertRaisesRegex(ValueError, "actual MSVC version"):
            self.validate()

    def test_incorrect_family_totals_reject(self):
        self.report["familyCounts"]["debug:ownership"] = 0
        with self.assertRaisesRegex(ValueError, "family counts"):
            self.validate()

    def test_changed_artifact_rejects(self):
        (self.root / "compiler-debug.exe").write_bytes(b"fabricated")
        with self.assertRaisesRegex(ValueError, "absent or changed"):
            self.validate()

    def test_unrun_report_rejects(self):
        self.report["status"] = "unrun"
        with self.assertRaisesRegex(ValueError, "unrun or failed"):
            self.validate()

    def test_failed_command_rejects(self):
        self.report["commands"][0]["exitStatus"] = 3
        with self.assertRaisesRegex(ValueError, "failed or incomplete"):
            self.validate()

    def test_omitted_mode_rejects(self):
        self.report["cases"] = [c for c in self.report["cases"] if c["mode"] == "debug"]
        with self.assertRaisesRegex(ValueError, "omitted"):
            self.validate()

    def test_omitted_family_rejects(self):
        self.report["cases"] = [c for c in self.report["cases"] if c["family"] != "ffi"]
        with self.assertRaisesRegex(ValueError, "omitted"):
            self.validate()

    def test_duplicate_case_rejects(self):
        self.report["cases"][-1] = copy.deepcopy(self.report["cases"][0])
        with self.assertRaisesRegex(ValueError, "duplicate matrix"):
            self.validate()

    def test_compile_only_rejects(self):
        for command in self.report["commands"]:
            if "all_scalars-" in command["argv"][0]:
                command["argv"][0] = "cl.exe"
        with self.assertRaisesRegex(ValueError, "compile-only"):
            self.validate()

    def test_zero_count_rejects(self):
        log = self.log().replace(f"L001_WINDOWS_TOTAL_CASES={len(expected_cases())}", "L001_WINDOWS_TOTAL_CASES=0")
        with self.assertRaisesRegex(CIGateError, "case count"):
            self.validate(log)

    def test_dirty_local_run_rejects(self):
        self.report["cleanCheckout"] = False
        with self.assertRaisesRegex(CIGateError, "dirty"):
            self.validate()

    def test_failed_ci_rejects(self):
        self.run["conclusion"] = "failure"
        with self.assertRaisesRegex(CIGateError, "failed"):
            self.validate()

    def test_skipped_matrix_rejects(self):
        self.jobs["jobs"][0]["steps"][-2]["conclusion"] = "skipped"
        with self.assertRaisesRegex(CIGateError, "required step"):
            self.validate()

    def test_revision_mismatch_rejects(self):
        self.run["head_sha"] = "b" * 40
        with self.assertRaisesRegex(CIGateError, "revision mismatch"):
            self.validate()

    def test_report_not_bound_to_authentic_log_rejects(self):
        log = self.log()
        (self.root / "report.json").write_text("fabricated")
        with self.assertRaisesRegex(CIGateError, "differs from authenticated"):
            self.validate(log)

    def test_windows_label_required(self):
        self.jobs["jobs"][0]["labels"] = ["ubuntu-24.04"]
        with self.assertRaisesRegex(CIGateError, "runner scope"):
            self.validate()

    def test_archive_traversal_rejects(self):
        path = self.root / "bad.zip"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("../escape", b"unsafe")
        with self.assertRaisesRegex(CIGateError, "unsafe"):
            extract_archive(path, self.root / "extracted")

    def test_wrapper_no_credentials_cannot_mark_passed(self):
        manifest_path = self.root / "evidence/gates-v1.json"
        manifest = read_json(DEFAULT_MANIFEST)
        for gate in manifest["gates"]:
            gate["status"] = "unrun"
        write_json_atomic(manifest_path, manifest)
        original = DEFAULT_MANIFEST.read_bytes()
        env = os.environ.copy()
        env.pop("GH_TOKEN", None)
        env.pop("GITHUB_TOKEN", None)
        env.update(L001_EVIDENCE_MANIFEST=str(manifest_path), L001_CI_STAGE_ROOT=str(self.root / "stage"))
        result = subprocess.run(["bash", str(ROOT / "tests/external/verify-ci.sh"), "windows-scope"],
                                env=env, cwd=ROOT, capture_output=True, timeout=30)
        self.assertNotEqual(result.returncode, 0)
        gate = next(g for g in read_json(manifest_path)["gates"] if g["id"] == "l001-windows-scope")
        self.assertEqual(gate["status"], "failed")
        self.assertEqual(DEFAULT_MANIFEST.read_bytes(), original)

    def operator_wrapper(self, overrides=None, mode="windows-scope", context=True, adapter=True):
        project = self.root / "operator-project"
        script = project / "tests/external/verify-ci.sh"
        script.parent.mkdir(parents=True)
        script.write_bytes((ROOT / "tests/external/verify-ci.sh").read_bytes())
        if context:
            data = project / "build/windows-evidence/accepted-windows.json"
            data.parent.mkdir(parents=True)
            data.write_text("{}\n")
        if adapter:
            helper = project / "build/publication-review/reverify-windows.py"
            helper.parent.mkdir(parents=True)
            # This probe proves routing, never external success or API access.
            helper.write_text('import sys\nprint("OPERATOR_SELECTION_ONLY")\nsys.exit(42)\n')
        env = os.environ.copy()
        for key in ("GH_TOKEN", "GITHUB_TOKEN", "L001_EVIDENCE_MANIFEST",
                    "L001_CI_REPOSITORY", "L001_CI_RUN_ID", "L001_CI_STAGE_ROOT"):
            env.pop(key, None)
        env.update(overrides or {})
        return subprocess.run(["bash", str(script), mode], env=env, cwd=project,
                              capture_output=True, timeout=30)

    def test_default_wrapper_rejects_private_operator_routing(self):
        result = self.operator_wrapper()
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(b"OPERATOR_SELECTION_ONLY", result.stdout)

    def test_explicit_manifest_disables_operator_routing(self):
        result = self.operator_wrapper({"L001_EVIDENCE_MANIFEST": str(self.root / "isolated.json")})
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(b"OPERATOR_SELECTION_ONLY", result.stdout)

    def test_explicit_ci_context_disables_operator_routing(self):
        result = self.operator_wrapper({"L001_CI_REPOSITORY": "example/l001", "L001_CI_RUN_ID": "123"})
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(b"OPERATOR_SELECTION_ONLY", result.stdout)

    def test_explicit_credential_disables_operator_routing(self):
        result = self.operator_wrapper({"GH_TOKEN": "nonsecret-offline-fixture"})
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(b"OPERATOR_SELECTION_ONLY", result.stdout)

    def test_explicit_staging_disables_operator_routing(self):
        result = self.operator_wrapper({"L001_CI_STAGE_ROOT": str(self.root / "isolated-stage")})
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(b"OPERATOR_SELECTION_ONLY", result.stdout)

    def test_missing_operator_adapter_fails(self):
        result = self.operator_wrapper(adapter=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(b"OPERATOR_SELECTION_ONLY", result.stdout)

    def test_absent_operator_context_keeps_core_path(self):
        result = self.operator_wrapper(context=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(b"OPERATOR_SELECTION_ONLY", result.stdout)

    def test_clean_gcc_never_uses_windows_operator(self):
        result = self.operator_wrapper(mode="clean-gcc")
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(b"OPERATOR_SELECTION_ONLY", result.stdout)

    def test_utf8_manifests_and_binary_stream_guards_exist(self):
        manifest = (ROOT / "compiler/windows-utf8.manifest").read_text()
        self.assertIn("activeCodePage", manifest)
        self.assertIn("UTF-8", manifest)
        for name in ("compiler/main.cpp", "compiler/mir.cpp"):
            source = (ROOT / name).read_text()
            self.assertIn("_setmode(_fileno(stdout), _O_BINARY)", source)
            self.assertIn("_setmode(_fileno(stderr), _O_BINARY)", source)


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(WindowsSelfTests)
    result = unittest.TextTestRunner(stream=sys.stdout, verbosity=1).run(suite)
    if not result.wasSuccessful():
        sys.exit(1)
    print(f"L001_CASES={result.testsRun}")
