#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted fixture probes for evidence reconciliation; run no external gates."""

import copy
import io
import json
from pathlib import Path
import tempfile
import unittest
from contextlib import redirect_stdout
from unittest.mock import patch

import evidence
import reconcile


class ReconciliationTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="l001-reconcile-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.snapshot = self.root / "build/snapshot"
        self.snapshot.mkdir(parents=True)
        for base in (self.root, self.snapshot):
            (base / "compiler").mkdir()
            (base / "compiler/main.cpp").write_text("int main() {}\n")
            (base / "schemas").mkdir()
            (base / "schemas/example.json").write_text("{}\n")
            (base / "CMakeLists.txt").write_text("project(fixture)\n")
            (base / "CMakePresets.json").write_text("{}\n")
        self.artifact = self.snapshot / "artifact"
        self.artifact.write_bytes(b"real artifact\n")
        self.capability = self.root / "schemas/capabilities-v1.json"
        self.capability.write_bytes((reconcile.ROOT / "schemas/capabilities-v1.json").read_bytes())
        self.log = self.root / "agent.log"
        self.log.write_text("EVIDENCE_GATE=l001-agent-evaluation:passed\n")
        self.receipt = self.root / "local.json"
        self.receipt.write_text("{}\n")
        self.index_path = self.root / "index.json"
        catalog = reconcile.read(reconcile.ROOT / "tests/external/gates-v1.json")
        gates = []
        for definition in catalog["gates"]:
            gate = definition["id"]
            if gate == reconcile.GATE:
                continue
            record_path = self.root / (gate + ".json")
            record = self.record(gate)
            record_path.write_text(json.dumps(record))
            gates.append({"id": gate,
                          "scope": "current_snapshot" if gate in reconcile.LOCAL_GATES else "historical",
                          "verifierCommand": definition["verifierCommand"],
                          "recordPath": record_path.name, "recordSha256": reconcile.digest(record_path),
                          "snapshotPath": "build/snapshot"})
        self.index = {"version": 1, "sourceRoot": str(self.root), "windowsOwnerRequired": True,
                      "fullBaseline": False, "localSuiteReceipt": self.receipt.name,
                      "capabilitiesPath": str(self.capability.relative_to(self.root)),
                      "capabilitiesSha256": reconcile.digest(self.capability),
                      "agentValidationLog": self.log.name,
                      "agentValidationLogSha256": reconcile.digest(self.log), "gates": gates}
        self.index_path.write_text(json.dumps(self.index))
        self.local = {"coverage": {"complete_aggregate": True, "backend": "gcc",
                                  "suite_count": 2, "total_cases": 3}}
        # Expensive specialized validators have their own independent suites.
        # These fixtures keep record hashing/status, gate policy and capabilities real.
        self.local_mock = self.enterContext(patch.object(reconcile, "validate_local_suite",
                                                        return_value=self.local))
        self.current_mock = self.enterContext(patch.object(reconcile, "validate_current_gate", return_value={}))
        self.agent_mock = self.enterContext(patch.object(reconcile, "validate_agent", return_value={}))

    def record(self, gate):
        return {"version": 1, "gateId": gate, "status": "passed", "recordedAtUtc": "2026-10-17T00:00:00Z",
                "environment": {"platform": "fixture", "machine": "fixture", "python": "3",
                                "workspace": str(self.snapshot)},
                "toolVersions": [{"argv": ["fixture", "--version"], "version": "fixture1", "exitStatus": 0}],
                "plannedCommands": [["fixture", "run"]], "plannedArtifacts": ["artifact"],
                "commands": [{"argv": ["fixture", "run"], "exitStatus": 0, "timedOut": False, "error": None}],
                "artifacts": [{"path": "artifact", "size": self.artifact.stat().st_size,
                               "sha256": reconcile.digest(self.artifact)}],
                "exitStatus": 0, "reason": None}

    def validate(self):
        return reconcile.validate_index(self.index, self.index_path, expected_root=self.root)

    def gate(self, gate="l001-cmake-gcc"):
        return next(item for item in self.index["gates"] if item["id"] == gate)

    def change_record(self, mutate, gate="l001-cmake-gcc"):
        item = self.gate(gate)
        path = self.root / item["recordPath"]
        value = reconcile.read(path)
        mutate(value)
        path.write_text(json.dumps(value))
        item["recordSha256"] = reconcile.digest(path)

    def reject(self):
        with self.assertRaises((ValueError, OSError, KeyError, TypeError)):
            self.validate()

    def test_honest_historical_audit_is_blocked(self):
        result = self.validate()
        self.assertTrue(result["auditValid"])
        self.assertFalse(result["baselineReady"])
        self.assertFalse(result["fullBaseline"])
        self.assertEqual({item["id"] for item in result["blockers"]},
                         {"l001-clean-ci", "l001-windows-scope"})

    def test_missing_gate(self):
        self.index["gates"].pop()
        self.reject()

    def test_duplicate_gate(self):
        self.index["gates"][-1] = copy.deepcopy(self.index["gates"][0])
        self.reject()

    def test_unknown_gate(self):
        self.gate()["id"] = "invented"
        self.reject()

    def test_owner_scope_required(self):
        self.index["windowsOwnerRequired"] = False
        self.reject()

    def test_no_full_language_claim(self):
        self.index["fullBaseline"] = True
        self.reject()

    def test_wrong_source_root(self):
        self.index["sourceRoot"] = str(self.snapshot)
        self.reject()

    def test_missing_receipt(self):
        del self.index["localSuiteReceipt"]
        self.reject()

    def test_focused_receipt_rejected(self):
        self.local["coverage"]["complete_aggregate"] = False
        self.reject()

    def test_zero_cases_rejected(self):
        self.local["coverage"]["total_cases"] = 0
        self.reject()

    def test_zero_suites_rejected(self):
        self.local["coverage"]["suite_count"] = 0
        self.reject()

    def test_non_gcc_receipt_rejected(self):
        self.local["coverage"]["backend"] = "clang"
        self.reject()

    def test_modified_record_rejected(self):
        (self.root / self.gate()["recordPath"]).write_text("{}")
        self.reject()

    def test_missing_artifact_rejected(self):
        self.artifact.unlink()
        self.reject()

    def test_changed_artifact_rejected(self):
        self.artifact.write_bytes(b"fabricated replacement")
        self.reject()

    def test_failed_command_rejected(self):
        self.change_record(lambda record: record["commands"][0].update(exitStatus=7))
        self.reject()

    def test_omitted_command_rejected(self):
        self.change_record(lambda record: record.update(commands=[]))
        self.reject()

    def test_omitted_artifact_rejected(self):
        self.change_record(lambda record: record.update(artifacts=[]))
        self.reject()

    def test_unrun_cannot_be_called_passed(self):
        self.change_record(lambda record: record.update(status="unrun"))
        self.reject()

    def test_wrong_gate_record_rejected(self):
        self.change_record(lambda record: record.update(gateId="l001-clean-ci"))
        self.reject()

    def test_unknown_scope_rejected(self):
        self.gate()["scope"] = "passed"
        self.reject()

    def test_stale_local_gate_cannot_be_historical(self):
        self.gate()["scope"] = "historical"
        self.reject()

    def test_missing_blocker_rejected(self):
        self.gate()["scope"] = "blocked"
        self.reject()

    def test_explicit_local_blocker_is_honest_not_pass(self):
        self.gate().update(scope="blocked", blocker="CMake unavailable")
        result = self.validate()
        self.assertFalse(result["baselineReady"])
        self.assertIn("l001-cmake-gcc", {item["id"] for item in result["blockers"]})

    def test_wrong_verifier_rejected(self):
        self.gate()["verifierCommand"] = "echo passed"
        self.reject()

    def test_snapshot_inputs_match(self):
        reconcile.compare_inputs(self.root, self.snapshot, ("compiler", "CMakeLists.txt"))

    def test_stale_snapshot_rejected(self):
        (self.root / "compiler/main.cpp").write_text("changed")
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.compare_inputs(self.root, self.snapshot, ("compiler",))

    def test_snapshot_omitted_file_rejected(self):
        (self.root / "compiler/new.cpp").write_text("new")
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.compare_inputs(self.root, self.snapshot, ("compiler",))

    def test_extra_snapshot_file_rejected(self):
        (self.snapshot / "compiler/removed.cpp").write_text("old")
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.compare_inputs(self.root, self.snapshot, ("compiler",))

    def snapshot_record(self):
        record = self.record("l001-cmake-gcc")
        before = reconcile.file_map(self.snapshot, ("compiler",))
        record["inputSnapshot"] = {"sourceRoot": str(self.snapshot), "before": before, "after": dict(before)}
        path = self.snapshot / "source-inputs-v1.json"
        path.write_text(json.dumps(record["inputSnapshot"]))
        record["artifacts"].append({"path": path.name, "size": path.stat().st_size,
                                    "sha256": reconcile.digest(path)})
        return record, before

    def test_execution_time_manifest_is_required(self):
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.validate_input_snapshot(self.record("l001-cmake-gcc"), self.snapshot,
                                               reconcile.file_map(self.snapshot, ("compiler",)))

    def test_execution_time_manifest_accepts_unchanged_inputs(self):
        record, before = self.snapshot_record()
        reconcile.validate_input_snapshot(record, self.snapshot, before)

    def test_documentation_support_manifest_needs_execution_binding(self):
        import doc_support
        record, before = self.snapshot_record()
        doc_support.stage(self.root, self.snapshot)
        required = dict(before)
        required[doc_support.MANIFEST] = reconcile.digest(self.snapshot / doc_support.MANIFEST)
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.validate_input_snapshot(record, self.snapshot, required)

    def test_fabricated_documentation_support_is_not_evidence(self):
        import doc_support
        doc_support.stage(self.root, self.snapshot)
        with self.assertRaises(doc_support.SupportError):
            doc_support.validate(self.snapshot,
                {"version": 1, "files": {"build/fake.json": "0" * 64}, "directories": []},
                current_root=self.root)

    def test_copied_new_source_cannot_reuse_old_record(self):
        record, before = self.snapshot_record()
        (self.snapshot / "compiler/main.cpp").write_text("new source")
        selected = reconcile.file_map(self.snapshot, ("compiler",))
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.validate_input_snapshot(record, self.snapshot, selected)

    def test_execution_manifest_changed_during_run(self):
        record, before = self.snapshot_record()
        record["inputSnapshot"]["after"] = {}
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.validate_input_snapshot(record, self.snapshot, before)

    def test_unhashed_execution_manifest_rejected(self):
        record, before = self.snapshot_record()
        record["artifacts"].pop()
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.validate_input_snapshot(record, self.snapshot, before)

    def test_partial_clang_manifest_rejected(self):
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.validate_complete_hashes({"compiler/main.cpp": "abc"},
                {"compiler/main.cpp": "abc", "README.md": "def"})

    def test_complete_clang_manifest_accepted(self):
        value = {"compiler/main.cpp": "abc", "README.md": "def"}
        reconcile.validate_complete_hashes(value, value)

    def matrix_observations(self):
        import clang_parity
        import sanitizer_matrix
        return [{"name": case["group"] + "/" + case["name"], "profiles": {
            profile: {backend: {"status": case["status"],
                                "stdout": clang_parity.encoded(b""),
                                "stderr": clang_parity.encoded(case["stderr"])}
                      for backend in ("gcc", "clang")}
            for profile in ("debug", "release")}} for case in sanitizer_matrix.CASES]

    def test_expected_matrix_outputs_accepted(self):
        reconcile.validate_matrix_observations(self.matrix_observations())

    def test_equally_wrong_backends_rejected(self):
        import sanitizer_matrix
        observations = self.matrix_observations()
        for backend in ("gcc", "clang"):
            observations[0]["profiles"]["debug"][backend]["status"] = 17
        with self.assertRaises(sanitizer_matrix.GateFailure):
            reconcile.validate_matrix_observations(observations)

    def test_capability_overclaim_rejected(self):
        value = reconcile.read(self.capability)
        value["unsupported"].remove("windows_target")
        self.capability.write_text(json.dumps(value))
        self.index["capabilitiesSha256"] = reconcile.digest(self.capability)
        self.reject()

    def test_path_escape_rejected(self):
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.resolve(self.root, "../outside")

    def test_invalid_raw_output_rejected(self):
        with self.assertRaises(reconcile.ReconciliationError):
            reconcile.raw_output({"base64": "eA==", "bytes": 1, "sha256": "0" * 64})

    def test_blocked_cli_never_prints_pass(self):
        output = io.StringIO()
        with patch.object(reconcile, "validate_index", return_value={
            "auditValid": True, "baselineReady": False, "status": "blocked"}), redirect_stdout(output):
            status = reconcile.main(["--index", str(self.index_path)])
        self.assertEqual(status, 1)
        self.assertNotIn("EVIDENCE_GATE=l001-evidence-reconciliation:passed", output.getvalue())

    def test_allow_blocked_is_audit_only(self):
        output = io.StringIO()
        with patch.object(reconcile, "validate_index", return_value={
            "auditValid": True, "baselineReady": False, "status": "blocked"}), redirect_stdout(output):
            status = reconcile.main(["--index", str(self.index_path), "--allow-blocked"])
        self.assertEqual(status, 0)
        self.assertIn("BASELINE_READINESS=blocked", output.getvalue())
        self.assertNotIn("EVIDENCE_GATE=l001-evidence-reconciliation:passed", output.getvalue())


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(ReconciliationTests)
    result = unittest.TextTestRunner(verbosity=1).run(suite)
    if result.wasSuccessful() and result.testsRun > 0:
        print(f"L001_CASES={result.testsRun}")
    raise SystemExit(0 if result.wasSuccessful() and result.testsRun > 0 else 1)
