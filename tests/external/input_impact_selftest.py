#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted input-selection and tampering probes; no external gate executes."""

import copy
import json
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch

import evidence
import input_impact as impact
import local_suite
import reconcile


class ImpactTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="l001-impact-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name) / "project"
        self.root.mkdir()
        for name in (*reconcile.CLANG_INPUTS, *reconcile.PRODUCTION,
                     *reconcile.SELECTED_INPUTS["l001-m2-sanitizers"],
                     *reconcile.SELECTED_INPUTS["l001-runtime-measurements"]):
            path = self.root / name
            if path.suffix or path.name in ("LICENSE-APACHE", "LICENSE-MIT", "NOTICE", ".gitignore", "compiler", "tests", "schemas"):
                if name in ("compiler", "tests", "schemas"):
                    path.mkdir(parents=True, exist_ok=True)
                else:
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_text("fixture\n")
            else:
                path.mkdir(parents=True, exist_ok=True)
        for name in ("compiler/main.cpp", "schemas/example.json", "docs/reference.md",
                     "tests/fixtures/text_runtime/lifetime.l001", "benchmarks/runtime/native_sources.py",
                     "tests/external/input_impact.py", "tests/external/reconcile.py",
                     "tests/external/local_suite.py"):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("fixture\n")
        (self.root / "README.md").write_text("Fixture with no external links.\n")
        (self.root / "tests/a.sh").write_text("exit 0\n")
        (self.root / "tests/all.sh").write_text('required_suites=(tests/a.sh)\n')
        for name in ("gates-v1.json", "cmake-gcc.plan.json", "m2-sanitizers.plan.json",
                     "runtime-measurements.plan.json"):
            shutil.copyfile(impact.ROOT / "tests/external" / name, self.root / "tests/external" / name)
        self.records = {}
        self.entries = []
        for definition in reconcile.read(self.root / "tests/external/gates-v1.json")["gates"]:
            gate = definition["id"]
            if gate == reconcile.GATE:
                continue
            workspace = self.root / "build" / gate
            snapshot = workspace / "source" if gate == "l001-clang-lld" else workspace
            if gate in reconcile.LOCAL_GATES:
                shutil.copytree(self.root, snapshot, ignore=shutil.ignore_patterns("build", "__pycache__"))
            else:
                workspace.mkdir(parents=True)
            record = self.record(gate, workspace, snapshot)
            path = self.root / "build" / (gate + ".json")
            path.write_text(json.dumps(record))
            self.records[gate] = (snapshot, record)
            self.entries.append({"id": gate, "scope": "current_snapshot" if gate in reconcile.LOCAL_GATES
                                 else "historical", "verifierCommand": definition["verifierCommand"],
                                 "recordPath": path.relative_to(self.root).as_posix(),
                                 "recordSha256": reconcile.digest(path),
                                 "snapshotPath": snapshot.relative_to(self.root).as_posix()})
        self.make_receipt()
        self.index = self.root / "build/index.json"
        self.index.write_text(json.dumps({"version": 1, "sourceRoot": str(self.root),
            "windowsOwnerRequired": True, "localSuiteReceipt": "build/gcc/receipt.json", "gates": self.entries}))

    def record(self, gate, workspace, snapshot):
        names = {"l001-cmake-gcc": "cmake-gcc", "l001-m2-sanitizers": "m2-sanitizers",
                 "l001-runtime-measurements": "runtime-measurements"}
        if gate in names:
            plan = reconcile.read(self.root / "tests/external" / (names[gate] + ".plan.json"))
        else:
            plan = {"commands": [{"argv": ["fixture-not-executed"]}], "artifacts": ["artifact"],
                    "tools": [{"name": "fixture", "argv": ["fixture", "--version"]}]}
        result = {"version": 1, "gateId": gate, "status": "passed", "recordedAtUtc": "fixture",
                  "environment": {"workspace": str(workspace), "platform": "fixture", "machine": "fixture",
                                  "python": "fixture"}, "exitStatus": 0, "reason": None,
                  "toolVersions": [{**tool, "version": "fixture", "exitStatus": 0} for tool in plan["tools"]],
                  "plannedCommands": [item["argv"] for item in plan["commands"]],
                  "plannedArtifacts": list(plan["artifacts"]),
                  "commands": [{"argv": item["argv"], "exitStatus": 0, "timedOut": False, "error": None}
                               for item in plan["commands"]], "artifacts": []}
        for name in plan["artifacts"]:
            path = workspace / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"fixture artifact, not real gate evidence\n")
        if gate in reconcile.LOCAL_GATES:
            before = evidence.input_files(snapshot)
            result["inputSnapshot"] = {"sourceRoot": str(snapshot), "before": before, "after": dict(before)}
            result["plannedArtifacts"].append(evidence.INPUT_SNAPSHOT_ARTIFACT)
            (workspace / evidence.INPUT_SNAPSHOT_ARTIFACT).write_text(json.dumps(result["inputSnapshot"]))
        for name in result["plannedArtifacts"]:
            path = workspace / name
            result["artifacts"].append({"path": name, "size": path.stat().st_size, "sha256": reconcile.digest(path)})
        return result

    def make_receipt(self):
        directory = self.root / "build/gcc"
        directory.mkdir()
        stdout = ("L001_SUITE_BACKEND=gcc\nL001_CASES=1\n"
                  "L001_SUITE_DURATION suite=tests/a.sh status=passed elapsed_ms=1 clock=fixture\n"
                  "suite passed: tests/a.sh (1 cases)\nL001_TOTAL_CASES=1\n")
        (directory / "stdout.log").write_text(stdout)
        (directory / "stderr.log").write_text("")
        before = local_suite.snapshot_inputs(self.root)
        result = {"kind": "l001-full-gcc-suite", "version": 1, "status": "passed", "exit_status": 0,
                  "timed_out": False, "argv": local_suite.COMMAND, "root": str(self.root), "cwd": str(self.root),
                  "inputs_before": before, "inputs_after": before, "registry": ["tests/a.sh"],
                  "coverage": local_suite.parse_aggregate(stdout, ["tests/a.sh"]),
                  "stdout": local_suite.artifact(directory / "stdout.log"),
                  "stderr": local_suite.artifact(directory / "stderr.log")}
        (directory / "receipt.json").write_text(json.dumps(result))

    def selected(self, gate):
        snapshot, record = self.records[gate]
        return impact.selected_impact(gate, self.root, snapshot, record)

    def mutate(self, name):
        path = self.root / name
        path.write_bytes(path.read_bytes() + b"changed\n")

    def test_all_local_input_selections_start_unchanged(self):
        for gate in reconcile.LOCAL_GATES:
            with self.subTest(gate=gate):
                result = self.selected(gate)
                self.assertEqual(result["assessment"], "inputs_unchanged_not_gate_pass")
                self.assertFalse(result["gatePassEstablished"])

    def test_docs_change_only_full_tree_gates(self):
        self.mutate("docs/reference.md")
        for gate in reconcile.LOCAL_GATES:
            with self.subTest(gate=gate):
                self.assertEqual(bool(self.selected(gate)["changes"]), gate == "l001-clang-lld")
        receipt = self.root / "build/gcc/receipt.json"
        self.assertEqual(impact.aggregate_impact(self.root, receipt)["assessment"], "refresh_required")

    def test_shared_build_helper_changes_sanitizers_and_runtime_not_cmake(self):
        self.mutate("tests/build_compiler.sh")
        for gate in reconcile.LOCAL_GATES:
            self.assertEqual(bool(self.selected(gate)["changes"]), gate != "l001-cmake-gcc")

    def test_native_compile_helper_changes_selected_gates(self):
        self.mutate("tests/native_cc.sh")
        for gate in reconcile.LOCAL_GATES:
            self.assertEqual(bool(self.selected(gate)["changes"]), gate != "l001-cmake-gcc")

    def test_text_fixture_changes_sanitizers_not_runtime_or_cmake(self):
        self.mutate("tests/fixtures/text_runtime/lifetime.l001")
        for gate in reconcile.LOCAL_GATES:
            self.assertEqual(bool(self.selected(gate)["changes"]), gate in ("l001-clang-lld", "l001-m2-sanitizers"))

    def test_runtime_generator_changes_runtime_not_sanitizers_or_cmake(self):
        self.mutate("benchmarks/runtime/native_sources.py")
        for gate in reconcile.LOCAL_GATES:
            self.assertEqual(bool(self.selected(gate)["changes"]), gate in ("l001-clang-lld", "l001-runtime-measurements"))

    def test_production_change_affects_every_local_gate(self):
        self.mutate("compiler/main.cpp")
        self.assertTrue(all(self.selected(gate)["changes"] for gate in reconcile.LOCAL_GATES))

    def test_added_selected_input(self):
        (self.root / "compiler/new.cpp").write_text("new\n")
        self.assertEqual(self.selected("l001-cmake-gcc")["changes"][0]["kind"], "added")

    def test_removed_selected_input(self):
        (self.root / "compiler/main.cpp").unlink()
        self.assertEqual(self.selected("l001-cmake-gcc")["changes"][0]["kind"], "removed")

    def test_missing_required_input_fails_closed(self):
        (self.root / "CMakeLists.txt").unlink()
        with self.assertRaises(ValueError):
            self.selected("l001-cmake-gcc")

    def test_changed_retained_snapshot_cannot_be_rebound(self):
        snapshot, _ = self.records["l001-cmake-gcc"]
        (snapshot / "compiler/main.cpp").write_text("fabricated current source\n")
        with self.assertRaises(ValueError):
            self.selected("l001-cmake-gcc")

    def test_absent_execution_hashes_reject(self):
        _, record = self.records["l001-cmake-gcc"]
        del record["inputSnapshot"]
        with self.assertRaises(ValueError):
            self.selected("l001-cmake-gcc")

    def test_modified_execution_manifest_rejects(self):
        snapshot, _ = self.records["l001-cmake-gcc"]
        (snapshot / evidence.INPUT_SNAPSHOT_ARTIFACT).write_text("{}\n")
        with self.assertRaises(ValueError):
            self.selected("l001-cmake-gcc")

    def test_failed_record_rejects(self):
        _, record = self.records["l001-cmake-gcc"]
        record["status"] = "failed"
        with self.assertRaises(ValueError):
            self.selected("l001-cmake-gcc")

    def test_unknown_gate_rejects(self):
        with self.assertRaises(ValueError):
            reconcile.required_gate_inputs(self.root, "invented")

    def test_plan_command_change_requires_refresh(self):
        path = self.root / "tests/external/cmake-gcc.plan.json"
        plan = reconcile.read(path)
        plan["commands"][0]["argv"].append("-DNEW=1")
        path.write_text(json.dumps(plan))
        result = self.selected("l001-cmake-gcc")
        self.assertTrue(result["requiredPlanChanged"])
        self.assertEqual(result["assessment"], "refresh_required")

    def test_plan_timeout_only_change_requires_refresh(self):
        path = self.root / "tests/external/cmake-gcc.plan.json"
        plan = reconcile.read(path)
        plan["commands"][0]["timeoutSeconds"] -= 1
        path.write_text(json.dumps(plan))
        result = self.selected("l001-cmake-gcc")
        self.assertTrue(result["requiredPlanChanged"])
        self.assertEqual(result["assessment"], "refresh_required")

    def test_same_selector_is_used_by_reconciliation(self):
        gate = "l001-cmake-gcc"
        snapshot, record = self.records[gate]
        with patch.object(reconcile, "validate_input_snapshot") as binding:
            reconcile.validate_current_gate(gate, record, self.root, snapshot)
            self.assertEqual(binding.call_args.args[2], reconcile.required_gate_inputs(self.root, gate))

    def test_ledger_has_every_gate_without_any_pass_claim(self):
        result = impact.assess(self.root, self.index)
        self.assertEqual(len(result["gates"]), 7)
        self.assertFalse(result["anyGatePassEstablished"])
        self.assertFalse(result["externalGatesExecuted"])
        self.assertEqual(impact.validate(result, self.root, self.index), result)

    def test_modified_partial_and_fake_pass_ledgers_reject(self):
        original = impact.assess(self.root, self.index)
        for kind in ("partial", "fake-pass", "hash"):
            value = copy.deepcopy(original)
            if kind == "partial":
                value["gates"].pop()
            elif kind == "fake-pass":
                value["gates"][0]["assessment"] = "passed"
            else:
                value["indexSha256"] = "0" * 64
            with self.subTest(kind=kind), self.assertRaises(ValueError):
                impact.validate(value, self.root, self.index)

    def test_stale_ledger_rejects(self):
        value = impact.assess(self.root, self.index)
        self.mutate("docs/reference.md")
        with self.assertRaises(ValueError):
            impact.validate(value, self.root, self.index)

    def test_missing_and_duplicate_gate_entries_reject(self):
        original = reconcile.read(self.index)
        for entries in (original["gates"][:-1], original["gates"][:-1] + [original["gates"][0]]):
            self.index.write_text(json.dumps({**original, "gates": entries}))
            with self.assertRaises(ValueError):
                impact.assess(self.root, self.index)

    def test_zero_or_partial_aggregate_cannot_support_ledger(self):
        path = self.root / "build/gcc/receipt.json"
        value = reconcile.read(path)
        value["coverage"]["total_cases"] = 0
        path.write_text(json.dumps(value))
        with self.assertRaises(ValueError):
            impact.assess(self.root, self.index)

    def test_changed_inputs_while_assessing_reject(self):
        original = local_suite.snapshot_inputs
        calls = 0

        def changing(root):
            nonlocal calls
            calls += 1
            result = original(root)
            if calls == 3:
                result["compiler/main.cpp"] = "0" * 64
            return result

        with patch.object(local_suite, "snapshot_inputs", side_effect=changing), self.assertRaises(ValueError):
            impact.assess(self.root, self.index)

    def test_evidence_outputs_do_not_stale_inputs(self):
        value = impact.assess(self.root, self.index)
        directory = self.root / "docs/evidence"
        directory.mkdir()
        (directory / "new-output.json").write_text("{}\n")
        self.assertEqual(impact.validate(value, self.root, self.index), value)


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(ImpactTests)
    result = unittest.TextTestRunner(verbosity=1).run(suite)
    if result.wasSuccessful() and result.testsRun > 0:
        print(f"L001_CASES={result.testsRun}")
    raise SystemExit(0 if result.wasSuccessful() and result.testsRun > 0 else 1)
