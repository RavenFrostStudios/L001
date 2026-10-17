#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Local fixture probes only; no external verifier script is executed."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from evidence import (DEFAULT_CATALOG, DEFAULT_MANIFEST, ROOT, EvidenceError, execute_plan,
                      read_json, validate_manifest, validate_plan,
                      write_json_atomic)


GATE = "l001-cmake-gcc"


class EvidenceSelfTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.workspace = self.base / "workspace"
        self.workspace.mkdir()
        self.manifest_path = self.base / "evidence/gates-v1.json"
        self.manifest = read_json(DEFAULT_MANIFEST)
        for gate in self.manifest["gates"]:
            gate["status"] = "unrun"
        write_json_atomic(self.manifest_path, self.manifest)
        self.plan = {
            "version": 1,
            "gateId": GATE,
            "tools": [{"name": "python", "argv": [sys.executable, "--version"]}],
            "commands": [{"argv": [sys.executable, "-c",
                                     "open('result.txt', 'wb').write(b'ok')"],
                          "timeoutSeconds": 10}],
            "artifacts": ["result.txt"],
        }

    def gate(self):
        return next(gate for gate in self.manifest["gates"] if gate["id"] == GATE)

    def record_path(self):
        return self.manifest_path.parent / self.gate()["recordPath"]

    def execute(self):
        validate_plan(self.plan, {gate["id"] for gate in self.manifest["gates"]})
        record = execute_plan(self.plan, self.workspace)
        write_json_atomic(self.record_path(), record)
        self.gate()["status"] = record["status"]
        write_json_atomic(self.manifest_path, self.manifest)
        return record

    def validate(self):
        validate_manifest(self.manifest, self.manifest_path)

    def test_registry_accepts_unrun_fixture(self):
        self.validate()
        self.assertTrue(all(gate["status"] == "unrun" for gate in self.manifest["gates"]))
        self.assertEqual(len(self.manifest["gates"]), 8)

    def test_gate_catalog_is_not_a_playlist(self):
        catalog = read_json(DEFAULT_CATALOG)
        self.assertEqual(set(catalog), {"version", "gates"})
        for gate in catalog["gates"]:
            self.assertEqual(set(gate), {"id", "createdBy", "verifierCommand"})

    def test_wrong_owner_rejects(self):
        self.gate()["createdBy"] = "unrelated-owner"
        with self.assertRaisesRegex(EvidenceError, "ownership mismatch"):
            self.validate()

    def test_wrong_verifier_command_rejects(self):
        self.gate()["verifierCommand"] = "bash tests/unrelated.sh"
        with self.assertRaisesRegex(EvidenceError, "command mismatch"):
            self.validate()

    def test_missing_catalog_gate_rejects(self):
        catalog = read_json(DEFAULT_CATALOG)
        catalog["gates"].pop()
        path = self.base / "catalog.json"
        write_json_atomic(path, catalog)
        with self.assertRaisesRegex(EvidenceError, "manifest mismatch"):
            validate_manifest(self.manifest, self.manifest_path, path)

    def test_duplicate_catalog_gate_rejects(self):
        catalog = read_json(DEFAULT_CATALOG)
        catalog["gates"].append(catalog["gates"][0])
        path = self.base / "catalog.json"
        write_json_atomic(path, catalog)
        with self.assertRaisesRegex(EvidenceError, "duplicate catalog"):
            validate_manifest(self.manifest, self.manifest_path, path)

    def test_playlists_always_ignored(self):
        repository = self.base / "ignore-probe"
        repository.mkdir()
        initialized = subprocess.run(["git", "init", "-q", str(repository)],
                                     capture_output=True, text=True)
        self.assertEqual(initialized.returncode, 0, initialized.stderr)
        (repository / ".gitignore").write_text((ROOT / ".gitignore").read_text())
        names = ["codexbell.playlist.json", "codexbell.phase-6.json",
                 "nested/codexbell.verifiers.json", ".codexbell.playlist.json"]
        checked = subprocess.run(["git", "-C", str(repository), "check-ignore",
                                  "--no-index", "--stdin"], input="\n".join(names) + "\n",
                                 capture_output=True, text=True)
        self.assertEqual(checked.returncode, 0, checked.stderr)
        self.assertEqual(checked.stdout.splitlines(), names)

    def test_no_tracked_bell_files(self):
        tracked = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z", "--full-name"],
                                 capture_output=True, text=True)
        self.assertEqual(tracked.returncode, 0, tracked.stderr)
        self.assertFalse([name for name in tracked.stdout.split("\0") if name and
                          Path(name).name.lower().startswith(("codexbell", ".codexbell"))])

    def test_success_fixture_has_complete_evidence(self):
        record = self.execute()
        self.assertEqual(record["status"], "passed")
        self.assertEqual(record["exitStatus"], 0)
        self.assertEqual(record["commands"][0]["argv"], self.plan["commands"][0]["argv"])
        self.assertTrue(record["toolVersions"][0]["version"])
        self.assertEqual(len(record["artifacts"][0]["sha256"]), 64)
        self.validate()

    def test_execution_snapshot_is_hashed_and_revalidated(self):
        source = self.workspace / "compiler/main.cpp"
        source.parent.mkdir()
        source.write_text("original source")
        record = self.execute()
        self.assertEqual(record["status"], "passed")
        self.assertEqual(record["inputSnapshot"]["before"], record["inputSnapshot"]["after"])
        self.assertIn("source-inputs-v1.json", record["plannedArtifacts"])
        self.validate()
        source.write_text("different source")
        with self.assertRaisesRegex(EvidenceError, "source inputs changed"):
            self.validate()

    def test_gate_cannot_change_its_source_and_pass(self):
        source = self.workspace / "compiler/main.cpp"
        source.parent.mkdir()
        source.write_text("original source")
        self.plan["commands"][0]["argv"] = [sys.executable, "-c",
            "open('result.txt','w').write('ok'); open('compiler/main.cpp','w').write('changed')"]
        record = self.execute()
        self.assertEqual(record["status"], "failed")
        self.assertIn("source inputs changed", record["reason"])
        self.validate()

    def test_old_sources_cannot_be_replaced_under_a_pass(self):
        source = self.workspace / "compiler/main.cpp"
        source.parent.mkdir()
        source.write_text("old")
        record = self.execute()
        source.write_text("new")
        record["inputSnapshot"]["before"]["compiler/main.cpp"] = "0" * 64
        record["inputSnapshot"]["after"] = record["inputSnapshot"]["before"].copy()
        write_json_atomic(self.record_path(), record)
        with self.assertRaises(EvidenceError):
            self.validate()

    def test_missing_tool_fails_closed(self):
        self.plan["tools"][0]["argv"] = [str(self.base / "missing-tool"), "--version"]
        record = self.execute()
        self.assertEqual(record["status"], "failed")
        self.assertEqual(record["exitStatus"], 127)
        self.assertEqual(record["commands"], [])
        self.validate()

    def test_missing_artifact_fails_closed(self):
        self.plan["commands"][0]["argv"] = [sys.executable, "-c", "print('ok')"]
        record = self.execute()
        self.assertEqual(record["status"], "failed")
        self.assertEqual(record["missingArtifacts"], ["result.txt"])
        self.validate()

    def test_preexisting_artifact_cannot_make_noop_pass(self):
        (self.workspace / "result.txt").write_bytes(b"stale")
        self.plan["commands"][0]["argv"] = [sys.executable, "-c", "pass"]
        record = self.execute()
        self.assertEqual(record["status"], "failed")
        self.assertEqual(record["preexistingArtifacts"], ["result.txt"])
        self.assertEqual(record["commands"], [])
        self.validate()

    def test_failed_command_fails_closed(self):
        self.plan["commands"][0]["argv"] = [sys.executable, "-c", "raise SystemExit(7)"]
        record = self.execute()
        self.assertEqual(record["status"], "failed")
        self.assertEqual(record["exitStatus"], 7)
        self.validate()

    def test_unrun_cannot_be_marked_passed(self):
        self.gate()["status"] = "passed"
        with self.assertRaisesRegex(EvidenceError, "missing gate evidence"):
            self.validate()

    def test_failed_command_cannot_be_fabricated_pass(self):
        self.plan["commands"][0]["argv"] = [sys.executable, "-c", "raise SystemExit(7)"]
        record = self.execute()
        record["status"] = "passed"
        self.gate()["status"] = "passed"
        write_json_atomic(self.record_path(), record)
        with self.assertRaisesRegex(EvidenceError, "failure status"):
            self.validate()

    def test_missing_tool_version_cannot_be_fabricated_pass(self):
        record = self.execute()
        record["toolVersions"] = []
        write_json_atomic(self.record_path(), record)
        with self.assertRaisesRegex(EvidenceError, "tool versions"):
            self.validate()

    def test_changed_artifact_cannot_be_fabricated_pass(self):
        self.execute()
        (self.workspace / "result.txt").write_bytes(b"tampered")
        with self.assertRaisesRegex(EvidenceError, "absent or changed"):
            self.validate()

    def test_removed_artifact_cannot_be_fabricated_pass(self):
        self.execute()
        (self.workspace / "result.txt").unlink()
        with self.assertRaisesRegex(EvidenceError, "absent or changed"):
            self.validate()

    def test_omitted_command_cannot_be_fabricated_pass(self):
        record = self.execute()
        record["commands"] = []
        write_json_atomic(self.record_path(), record)
        with self.assertRaisesRegex(EvidenceError, "omitted a command"):
            self.validate()

    def test_missing_environment_cannot_be_fabricated_pass(self):
        record = self.execute()
        record["environment"] = {}
        write_json_atomic(self.record_path(), record)
        with self.assertRaisesRegex(EvidenceError, "environment"):
            self.validate()

    def test_cli_refuses_unrun_required_gate(self):
        result = subprocess.run([sys.executable, str(ROOT / "tests/external/evidence.py"),
                                 "validate", "--manifest", str(self.manifest_path),
                                 "--require-passed", GATE],
                                capture_output=True, text=True, timeout=10)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("not passed", result.stderr)

    def test_cli_runs_only_local_fixture_and_validates(self):
        plan_path = self.base / "plan.json"
        plan_path.write_text(json.dumps(self.plan), encoding="utf-8")
        result = subprocess.run([sys.executable, str(ROOT / "tests/external/evidence.py"),
                                 "run", "--manifest", str(self.manifest_path),
                                 "--plan", str(plan_path), "--workspace", str(self.workspace)],
                                capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("EVIDENCE_GATE=l001-cmake-gcc:passed", result.stdout)
        validate = subprocess.run([sys.executable, str(ROOT / "tests/external/evidence.py"),
                                   "validate", "--manifest", str(self.manifest_path),
                                   "--require-passed", GATE],
                                  capture_output=True, text=True, timeout=10)
        self.assertEqual(validate.returncode, 0, validate.stderr)

    def test_artifact_path_cannot_escape_workspace(self):
        self.plan["artifacts"] = ["../outside.txt"]
        validate_plan(self.plan, {gate["id"] for gate in self.manifest["gates"]})
        with self.assertRaisesRegex(EvidenceError, "escapes workspace"):
            execute_plan(self.plan, self.workspace)


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(EvidenceSelfTests)
    result = unittest.TextTestRunner(stream=sys.stdout, verbosity=1).run(suite)
    if not result.wasSuccessful():
        sys.exit(1)
    print(f"L001_CASES={result.testsRun}")
