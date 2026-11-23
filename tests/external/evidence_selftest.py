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
from unittest.mock import patch

import source_privacy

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
        context = source_privacy.validate(ROOT)
        if context["kind"] == "frozen-source":
            self.assertGreater(context["fileCount"], 0)
            self.assertEqual(context["identitySha256"], source_privacy.digest(ROOT / source_privacy.IDENTITY))
            return
        tracked = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z", "--full-name"],
                                 capture_output=True, text=True)
        self.assertEqual(tracked.returncode, 0, tracked.stderr)
        self.assertFalse([name for name in tracked.stdout.split("\0") if name and
                          Path(name).name.lower().startswith(("codexbell", ".codexbell"))])

    def source_fixture(self):
        root = self.base / "plain"
        root.mkdir()
        (root / "main.txt").write_text("reviewed bytes\n")
        files = source_privacy.inventory(root)
        pin = source_privacy.seal(root, files, {"kind": "reviewed-publication"})
        return root, pin

    def test_frozen_source_validates_exact_reviewed_inventory(self):
        root, pin = self.source_fixture()
        context = source_privacy.validate(root, pin=pin)
        self.assertEqual(context["kind"], "frozen-source")
        self.assertEqual(context["fileCount"], 1)
        self.assertEqual(context["inventorySha256"], source_privacy.object_hash(source_privacy.inventory(root)))

    def test_plain_source_without_pin_rejects(self):
        root, _ = self.source_fixture()
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate(root, pin="")

    def test_missing_snapshot_identity_rejects(self):
        root, pin = self.source_fixture()
        (root / source_privacy.IDENTITY).unlink()
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate(root, pin=pin)

    def test_wrong_snapshot_pin_rejects(self):
        root, _ = self.source_fixture()
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate(root, pin="0" * 64)

    def test_modified_snapshot_identity_rejects(self):
        root, pin = self.source_fixture()
        with (root / source_privacy.IDENTITY).open("a") as stream:
            stream.write(" ")
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate(root, pin=pin)

    def test_modified_frozen_file_rejects(self):
        root, pin = self.source_fixture()
        (root / "main.txt").write_text("changed")
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate(root, pin=pin)

    def test_missing_frozen_file_rejects(self):
        root, pin = self.source_fixture()
        (root / "main.txt").unlink()
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate(root, pin=pin)

    def test_unlisted_frozen_file_rejects(self):
        root, pin = self.source_fixture()
        (root / "unreviewed.txt").write_text("unreviewed")
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate(root, pin=pin)

    def test_bell_file_leak_rejects_even_if_listed(self):
        root, _ = self.source_fixture()
        for name in ("codexbell.phase-99.json", "nested/.CoDeXbElL.state.json"):
            with self.subTest(name=name):
                files = {name: {"bytes": 0, "sha256": "0" * 64}}
                with self.assertRaises(source_privacy.PrivacyError):
                    source_privacy.validate_inventory(files)

    def test_private_file_leak_rejects_even_if_listed(self):
        for name in (".aws/credentials", "nested/private/note.md", ".env.local", ".ssh/id_ed25519"):
            with self.subTest(name=name):
                with self.assertRaises(source_privacy.PrivacyError):
                    source_privacy.validate_inventory({name: {"bytes": 0, "sha256": "0" * 64}})

    def test_actual_bell_or_private_file_leak_rejects(self):
        root, pin = self.source_fixture()
        for name in ("codexbell.verifiers.json", ".env.secret", "private"):
            path = root / name
            path.write_text("private")
            with self.assertRaises(source_privacy.PrivacyError):
                source_privacy.validate(root, pin=pin)
            path.unlink()

    def test_snapshot_path_escape_rejects(self):
        for name in ("../outside", "/outside", "dir/../file", "dir\\file", "dir//file"):
            with self.subTest(name=name):
                with self.assertRaises(source_privacy.PrivacyError):
                    source_privacy.validate_inventory({name: {"bytes": 0, "sha256": "0" * 64}})

    def test_snapshot_symlink_rejects(self):
        root, pin = self.source_fixture()
        (root / "alias").symlink_to("main.txt")
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate(root, pin=pin)

    def test_identity_symlink_rejects(self):
        root, pin = self.source_fixture()
        identity = root / source_privacy.IDENTITY
        identity.rename(root / "original.json")
        identity.symlink_to("original.json")
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate(root, pin=pin)

    def test_generated_outputs_do_not_rewrite_frozen_source_identity(self):
        root, pin = self.source_fixture()
        (root / "build").mkdir()
        (root / "build/generated.c").write_text("generated")
        self.assertEqual(source_privacy.validate(root, pin=pin)["identitySha256"], pin)

    def test_source_inventory_cannot_include_generated_outputs(self):
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate_inventory({"build/fake.c": {"bytes": 0, "sha256": "0" * 64}})

    def test_snapshot_identity_is_not_resealed_during_validation(self):
        root, pin = self.source_fixture()
        with self.assertRaises(FileExistsError):
            source_privacy.seal(root, source_privacy.inventory(root), {"kind": "reviewed-publication"})
        self.assertEqual(source_privacy.digest(root / source_privacy.IDENTITY), pin)

    def test_invalid_snapshot_identity_and_hash_reject(self):
        root, _ = self.source_fixture()
        path = root / source_privacy.IDENTITY
        original = json.loads(path.read_text())
        for field, value in (("version", 2), ("kind", "checkout"), ("files", {}),
                             ("inventorySha256", "0" * 64), ("origin", {})):
            with self.subTest(field=field):
                path.write_text(json.dumps(original | {field: value}))
                with self.assertRaises(source_privacy.PrivacyError):
                    source_privacy.validate(root, pin=source_privacy.digest(path))

    def test_duplicate_identity_key_rejects(self):
        root, _ = self.source_fixture()
        path = root / source_privacy.IDENTITY
        path.write_text('{"version":1,"version":1}')
        with self.assertRaises(source_privacy.PrivacyError):
            source_privacy.validate(root, pin=source_privacy.digest(path))

    def test_plain_child_never_inherits_parent_checkout(self):
        parent = self.base / "parent"
        parent.mkdir()
        initialized = subprocess.run(["git", "init", "-q", str(parent)], capture_output=True)
        self.assertEqual(initialized.returncode, 0)
        child = parent / "child"
        child.mkdir()
        with self.assertRaisesRegex(source_privacy.PrivacyError, "explicit snapshot"):
            source_privacy.validate(child, pin="")

    def test_checkout_identity_checks_root_and_tracked_bell_files(self):
        root = self.base / "checkout"
        (root / ".git").mkdir(parents=True)
        top = subprocess.CompletedProcess([], 0, str(root) + "\n", "")
        clean = subprocess.CompletedProcess([], 0, "compiler/main.cpp\0", "")
        leak = subprocess.CompletedProcess([], 0, "nested/codexbell.phase-1.json\0", "")
        with patch("source_privacy.subprocess.run", side_effect=[top, clean]):
            self.assertEqual(source_privacy.validate(root, pin="")["kind"], "checkout")
        with patch("source_privacy.subprocess.run", side_effect=[top, leak]):
            with self.assertRaises(source_privacy.PrivacyError):
                source_privacy.validate(root, pin="")
        wrong = subprocess.CompletedProcess([], 0, str(self.base) + "\n", "")
        with patch("source_privacy.subprocess.run", return_value=wrong):
            with self.assertRaisesRegex(source_privacy.PrivacyError, "root mismatch"):
                source_privacy.validate(root, pin="")

    def test_checkout_cannot_be_relabelled_as_snapshot(self):
        root, pin = self.source_fixture()
        (root / ".git").mkdir()
        with self.assertRaisesRegex(source_privacy.PrivacyError, "ambiguous"):
            source_privacy.validate(root, pin=pin)

    def test_pinned_snapshot_is_bound_in_local_receipt_inputs_and_environment(self):
        import local_suite
        root, pin = self.source_fixture()
        (root / "compiler").mkdir()
        (root / "compiler/main.cpp").write_text("fixture")
        (root / "tests").mkdir()
        (root / "tests/all.sh").write_text("fixture")
        with patch.dict("os.environ", {source_privacy.PIN: pin, "L001_TEST_COMPILER": "stale"}):
            self.assertEqual(local_suite.clean_env()[source_privacy.PIN], pin)
            self.assertNotIn("L001_TEST_COMPILER", local_suite.clean_env())
            self.assertEqual(local_suite.environment()["variables"][source_privacy.PIN], pin)
            self.assertEqual(local_suite.snapshot_inputs(root)[source_privacy.IDENTITY], pin)

    def test_aggregate_privacy_preflight_rejects_before_compiler_construction(self):
        import os
        env = os.environ.copy()
        env[source_privacy.PIN] = "0" * 64
        result = subprocess.run(["bash", str(ROOT / "tests/all.sh")], env=env,
                                capture_output=True, text=True, timeout=60)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Source privacy check failed", result.stderr)
        self.assertNotIn("L001_SUITE_BACKEND=", result.stdout)

    def test_private_module_visibility_fixture_is_not_private_metadata(self):
        root, _ = self.source_fixture()
        path = root / "tests/fixtures/modules/private/main.l001"
        path.parent.mkdir(parents=True)
        path.write_text("module main;\n")
        files = source_privacy.inventory(root)
        self.assertIn(path.relative_to(root).as_posix(), files)
        self.assertIn("tests/fixtures/modules/private/main.l001", files)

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
