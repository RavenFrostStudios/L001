#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted offline qualification smoke and fail-closed evidence regressions."""
from copy import deepcopy
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "benchmarks/agent"))
import pilot_numeric as numeric
import pilot_qualify as qualification


class FixtureEvidenceTests(unittest.TestCase):
    family = "numeric"
    fixtures = numeric
    algorithm_file = "arithmetic.l001"
    minimum_hidden_cases = 100

    @classmethod
    def setUpClass(cls):
        cls.network = patch("urllib.request.OpenerDirector.open", side_effect=AssertionError("offline qualification called network"))
        cls.network.start()
        cls.addClassCleanup(cls.network.stop)
        cls.tmp = tempfile.TemporaryDirectory(prefix="agent-" + cls.family + "-tests-", dir=ROOT / "build")
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.output = Path(cls.tmp.name) / "smoke"
        cls.compiler = Path(os.environ["L001_TEST_COMPILER"])
        cls.report = qualification.qualify(cls.output, cls.compiler, [104729], public=True, family=cls.family)
        if not cls.report["qualified"]:
            raise AssertionError(cls.family + " reference/mutation smoke failed; see qualification output")

    def corrupt(self, changes):
        originals = {path: path.read_bytes() for path, _ in changes}
        try:
            for path, value in changes:
                path.write_bytes(value)
            with self.assertRaises((ValueError, OSError)):
                qualification.validate_report(self.output, self.compiler)
        finally:
            for path, value in originals.items():
                path.write_bytes(value)

    def report_change(self, change):
        value = deepcopy(self.report)
        change(value)
        self.corrupt([(self.output / "qualification.json", json.dumps(value).encode())])

    def first_result_change(self, change):
        report = deepcopy(self.report)
        path = self.output / report["reports"][0]["path"]
        result = json.loads(path.read_text())
        change(result)
        encoded = json.dumps(result).encode()
        report["reports"][0]["sha256"] = qualification.hashlib.sha256(encoded).hexdigest()
        self.corrupt([(path, encoded), (self.output / "qualification.json", json.dumps(report).encode())])

    def test_all_public_cases_in_hidden(self):
        for task in self.fixtures.TASKS:
            hidden = self.fixtures.cases(task, 104729)
            self.assertGreater(len(hidden), self.minimum_hidden_cases)
            self.assertTrue(all(case in hidden for case in self.fixtures.cases(task, 104729, True)))

    def test_seeds_reproducible_and_distinct(self):
        for task in self.fixtures.TASKS:
            self.assertEqual(self.fixtures.cases(task, 104729), self.fixtures.cases(task, 104729))
            self.assertNotEqual(self.fixtures.cases(task, 104729), self.fixtures.cases(task, 130363))

    def test_three_source_modules_each_language(self):
        for task in self.fixtures.TASKS:
            for language in qualification.LANGUAGES:
                for variant in ("reference", "starter", "mutant"):
                    sources = self.fixtures.sources(language, task, variant)
                    self.assertEqual(len(sources), 3)
                    self.assertTrue(all(len(v.encode()) < 32768 and "RavenFrostStudios" in v for v in sources.values()))

    def test_smoke_references_both_profiles(self):
        self.assertEqual(self.report["reference_cases"], 6 * sum(len(self.fixtures.cases(task,104729,True)) for task in self.fixtures.TASKS))
        self.assertEqual(self.report["mutation_profiles_rejected"], 6 * len(self.fixtures.TASKS))
        self.assertEqual(len(self.report["reports"]), 6 * len(self.fixtures.TASKS))
        qualification.validate_report(self.output, self.compiler)

    def test_local_results_never_provider_evidence(self):
        self.assertEqual(self.report["provider_calls"], 0)
        self.assertFalse(self.report["external_gate_passed"])
        self.assertFalse(self.report["paid_execution_ready"])
        self.assertEqual(self.report["remaining_task_count"], 24 - len(self.fixtures.TASKS))
        self.assertEqual(self.report["independent_review"], "pending")

    def test_missing_record_rejected(self):
        self.report_change(lambda r: r["reports"].pop())

    def test_duplicate_record_rejected(self):
        self.report_change(lambda r: r["reports"].__setitem__(1, r["reports"][0]))

    def test_zero_case_count_rejected(self):
        self.first_result_change(lambda r: r.__setitem__("cases_per_profile", 0))

    def test_inflated_count_rejected(self):
        self.report_change(lambda r: r.__setitem__("reference_cases", 9999))

    def test_missing_release_rejected(self):
        self.first_result_change(lambda r: r["profiles"].pop())

    def test_fabricated_success_failed_exit_rejected(self):
        self.first_result_change(lambda r: r["profiles"][0]["run"].__setitem__("exit_status", 1))

    def test_compile_only_rejected(self):
        self.first_result_change(lambda r: r["profiles"][0].__setitem__("run", None))

    def test_absent_artifact_rejected(self):
        path = self.output / self.report["reports"][0]["path"]
        binary = path.parent / "project/accepted-debug"
        hidden = binary.with_suffix(".saved")
        binary.rename(hidden)
        try:
            with self.assertRaises(ValueError):
                qualification.validate_report(self.output, self.compiler)
        finally:
            hidden.rename(binary)

    def test_changed_driver_rejected(self):
        path = (self.output / self.report["reports"][0]["path"]).parent / "project/src/main.l001"
        self.corrupt([(path, b"module main; fn main() -> I32 { return 0; }")])

    def test_changed_sources_rejected(self):
        path = (self.output / self.report["reports"][0]["path"]).parent / "project/src/api" / self.algorithm_file
        self.corrupt([(path, path.read_bytes() + b"// altered\n")])

    def test_tool_version_absent_rejected(self):
        self.report_change(lambda r: r["versions"].pop("gcc"))

    def test_forged_paid_readiness_rejected(self):
        self.report_change(lambda r: r.__setitem__("paid_execution_ready", True))

    def test_bound_report_validates(self):
        qualification.validate_report(self.output, self.compiler, qualification.digest(self.output / "qualification.json"))

    def test_wrong_historical_report_hash_rejected(self):
        with self.assertRaises(ValueError):
            qualification.validate_report(self.output, self.compiler, "0" * 64)

    def test_bound_report_still_rejects_changed_snapshot(self):
        path = self.output / "infrastructure/benchmarks/agent/pilot_numeric.py"
        original = path.read_bytes()
        expected = qualification.digest(self.output / "qualification.json")
        try:
            path.write_bytes(original + b"# altered\n")
            with self.assertRaises(ValueError):
                qualification.validate_report(self.output, self.compiler, expected)
        finally:
            path.write_bytes(original)

    def test_unknown_fixture_family_rejected(self):
        self.report_change(lambda r: r.__setitem__("fixture_family", "unreviewed"))

    def test_infrastructure_drift_rejected(self):
        self.report_change(lambda r: r.__setitem__("infrastructure_unchanged", False))

    def test_modified_infrastructure_snapshot_rejected(self):
        path = self.output / "infrastructure/benchmarks/agent/pilot_numeric.py"
        self.corrupt([(path, path.read_bytes() + b"# modified snapshot\n")])

    def test_missing_infrastructure_snapshot_rejected(self):
        path = self.output / "infrastructure/benchmarks/agent/pilot_numeric.py"
        saved = path.with_suffix(".saved")
        path.rename(saved)
        try:
            with self.assertRaises(ValueError):
                qualification.validate_report(self.output, self.compiler)
        finally:
            saved.rename(path)

    def test_mutation_timeout_not_a_caught_defect(self):
        self.assertFalse(self.mutated_profile("run", "timed_out", True))

    def test_mutation_build_failure_not_a_caught_defect(self):
        self.assertFalse(self.mutated_profile("build", "exit_status", 1))

    def test_mutation_crash_not_a_caught_defect(self):
        self.assertFalse(self.mutated_profile("run", "exit_status", -11))

    def test_mutation_truncated_output_not_a_caught_defect(self):
        self.assertFalse(self.mutated_profile("run", "output_truncated", True))

    def test_mutation_missing_runtime_module_not_a_caught_defect(self):
        self.assertFalse(self.mutated_profile("run", "stderr", "ModuleNotFoundError\n", "python"))

    def mutated_profile(self, stage, key, value, language="cpp"):
        path = next(r["path"] for r in self.report["reports"] if f"-{language}-mutant/" in r["path"])
        result = json.loads((self.output / path).read_text())
        item = result["profiles"][0]
        item[stage][key] = value
        return qualification.profile_passes(item, language, "mutant", 3)

    def test_existing_output_rejected(self):
        with self.assertRaises(ValueError):
            qualification.new_output(self.output)

    def test_outside_output_rejected(self):
        with self.assertRaises(ValueError):
            qualification.new_output(Path(self.tmp.name).parent.parent / "forbidden")


class NumericTests(FixtureEvidenceTests):
    def test_saturating_extremes(self):
        self.assertEqual(numeric.oracle(numeric.TASKS[0], numeric.MAX, 1), numeric.MAX)
        self.assertEqual(numeric.oracle(numeric.TASKS[0], numeric.MIN, -1), numeric.MIN)
        self.assertEqual(numeric.oracle(numeric.TASKS[0], numeric.MIN, numeric.MAX), -1)

    def test_midpoint_floor_and_full_width(self):
        self.assertEqual(numeric.oracle(numeric.TASKS[1], numeric.MIN, numeric.MAX), -1)
        self.assertEqual(numeric.oracle(numeric.TASKS[1], -3, 0), -2)
        with self.assertRaises(ValueError):
            numeric.oracle(numeric.TASKS[1], 2, 1)

    def test_euclidean_identity_nonnegative_remainder(self):
        for a, b, value in numeric.cases(numeric.TASKS[2], 104729):
            if isinstance(value, tuple):
                q, r = value
                self.assertEqual(a, b * q + r)
                self.assertTrue(0 <= r < abs(b))
                self.assertTrue(numeric.MIN <= q <= numeric.MAX)
        self.assertEqual(numeric.oracle(numeric.TASKS[2], numeric.MIN, -1), "Overflow")
        self.assertEqual(numeric.oracle(numeric.TASKS[2], 1, 0), "Zero")

    def test_product_uses_arbitrary_precision_domain(self):
        for a, b, value in numeric.cases(numeric.TASKS[3], 104729):
            expected = a * b
            self.assertEqual(value, expected if numeric.MIN <= expected <= numeric.MAX else None)

    def test_invalid_domain_rejected(self):
        for a in (True, 1.0, numeric.MAX + 1, numeric.MIN - 1):
            with self.assertRaises(ValueError):
                numeric.oracle(numeric.TASKS[0], a, 0)


if __name__ == "__main__":
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(NumericTests))
    if result.wasSuccessful():
        print(f"L001_CASES={result.testsRun + NumericTests.report['reference_cases'] + NumericTests.report['mutation_profiles_rejected']}")
    sys.exit(0 if result.wasSuccessful() else 1)
