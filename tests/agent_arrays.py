#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline array-task qualification, preservation checks and fault injection."""
import sys
import unittest
from unittest.mock import patch
from agent_numeric import FixtureEvidenceTests, qualification
import pilot_arrays as arrays


class ArrayTests(FixtureEvidenceTests):
    family = "arrays"
    fixtures = arrays
    algorithm_file = "algorithm.l001"
    minimum_hidden_cases = 10

    def test_run_lengths_reconstruct_input_and_keep_nonadjacent_runs(self):
        for values, _, runs in arrays.cases(arrays.TASKS[0], 104729):
            rebuilt = [value for value, count in runs for _ in range(count)]
            self.assertEqual(rebuilt, list(values))
            self.assertTrue(all(count > 0 for _, count in runs))
            self.assertTrue(all(a[0] != b[0] for a, b in zip(runs, runs[1:])))
        self.assertEqual(arrays.oracle(arrays.TASKS[0], [1, 2, 1], None), [(1, 1), (2, 1), (1, 1)])

    def test_partition_keeps_stable_order_and_multiset(self):
        for values, pivot, result in arrays.cases(arrays.TASKS[1], 104729):
            below = [v for v in values if v < pivot]
            above = [v for v in values if v >= pivot]
            self.assertEqual(result, below + above)
            self.assertEqual(sorted(result), sorted(values))
        values, pivot, _ = arrays.cases(arrays.TASKS[1], 104729, True)[-1]
        below = [v for v in values if v < pivot]
        self.assertNotEqual(below, list(reversed(below)))

    def test_prefix_is_maximal_and_sum_is_representable(self):
        for values, limit, (count, total) in arrays.cases(arrays.TASKS[2], 104729):
            self.assertTrue(0 <= count <= len(values))
            self.assertEqual(total, sum(values[:count]))
            self.assertTrue(0 <= total <= limit <= arrays.MAX)
            if count < len(values):
                self.assertGreater(total + values[count], limit)
        self.assertEqual(arrays.oracle(arrays.TASKS[2], [arrays.MAX, 0, 1], arrays.MAX), (2, arrays.MAX))
        self.assertEqual(arrays.oracle(arrays.TASKS[2], [2, 9, 1], 3), (1, 2))

    def test_rotation_full_width_empty_and_inverse(self):
        for values, offset, result in arrays.cases(arrays.TASKS[3], 104729):
            self.assertEqual(len(result), len(values))
            self.assertEqual(sorted(result), sorted(values))
            if values:
                reverse_offset = (len(values) - offset % len(values)) % len(values)
                self.assertEqual(arrays.oracle(arrays.TASKS[3], result, reverse_offset), list(values))
        self.assertEqual(arrays.oracle(arrays.TASKS[3], [], arrays.USIZE_MAX), [])
        self.assertEqual(arrays.oracle(arrays.TASKS[3], [1, 2], arrays.USIZE_MAX), [2, 1])

    def test_bad_array_domain_rejected(self):
        for values in ([True], [1.5], [arrays.MAX + 1], [arrays.MIN - 1]):
            with self.assertRaises(ValueError):
                arrays.oracle(arrays.TASKS[0], values, None)
        for task, values, arg in ((arrays.TASKS[1], [], True), (arrays.TASKS[1], [], arrays.MAX + 1),
                                  (arrays.TASKS[2], [-1], 1), (arrays.TASKS[2], [], -1),
                                  (arrays.TASKS[3], [], -1), (arrays.TASKS[3], [], arrays.USIZE_MAX + 1)):
            with self.assertRaises(ValueError):
                arrays.oracle(task, values, arg)

    def test_returned_lists_are_not_input_aliases(self):
        # An alias initially has exactly the right values; post-call mutation must catch it.
        task = arrays.TASKS[1]
        sources = arrays.sources("python", task, "reference")
        sources["src/api/algorithm.py"] = "def partition(values, pivot):\n    return values\n"
        with patch.object(arrays, "sources", return_value=sources), patch.object(arrays, "cases", return_value=[((1, 2), 2, [1, 2])]):
            result = qualification.check(self.output.parent / "alias-probe", "python", task, 104729,
                                         "reference", self.compiler, public=True, family="arrays")
        self.assertFalse(result["qualified"])
        for profile in result["profiles"]:
            self.assertEqual(profile["run"]["exit_status"], 1)
            self.assertEqual(profile["run"]["stderr"], "RuntimeError\n")

    def test_injected_oracle_fault_is_detected_in_both_modes(self):
        task = arrays.TASKS[0]
        original = arrays.oracle
        def broken_oracle(task, values, argument):
            correct = original(task, values, argument)
            return [(0, 1)] if not values else correct
        with patch.object(arrays, "oracle", side_effect=broken_oracle):
            result = qualification.check(self.output.parent / "oracle-probe", "python", task, 104729,
                                         "reference", self.compiler, public=True, family="arrays")
        self.assertFalse(result["qualified"])
        self.assertEqual([p["run"]["exit_status"] for p in result["profiles"]], [1, 1])

    def test_fixed_seeds_cover_all_promised_boundaries(self):
        study = qualification.json.loads(qualification.STUDY.read_text())
        for seed in study["fixture_seeds"]:
            for task in arrays.TASKS:
                cases = arrays.cases(task, seed)
                self.assertTrue(any(not values for values, _, _ in cases))
                self.assertTrue(any(len(values) == 1 for values, _, _ in cases))
                self.assertTrue(all(len(values) <= 10 for values, _, _ in cases))
            self.assertTrue(any(offset == arrays.USIZE_MAX and values for values, offset, _ in arrays.cases(arrays.TASKS[3], seed)))


if __name__ == "__main__":
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(ArrayTests))
    if result.wasSuccessful():
        print(f"L001_CASES={result.testsRun + ArrayTests.report['reference_cases'] + ArrayTests.report['mutation_profiles_rejected'] + 4}")
    sys.exit(0 if result.wasSuccessful() else 1)
