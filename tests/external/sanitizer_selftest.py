#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline checks for the generated-program sanitizer gate's fail-closed rules."""

from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import sanitizer_matrix as gate


class SanitizerGateTests(unittest.TestCase):
    def test_inventory_covers_all_required_groups(self):
        gate.validate_inventory()

    def test_missing_fixture_rejects(self):
        cases = list(gate.CASES)
        cases[0] = {**cases[0], "name": "absent_source_fixture"}
        with self.assertRaisesRegex(gate.GateFailure, "fixture missing"):
            gate.validate_inventory(cases)

    def test_omitted_group_rejects(self):
        cases = [item for item in gate.CASES if item["group"] != "question_mark"]
        with self.assertRaisesRegex(gate.GateFailure, "group missing"):
            gate.validate_inventory(cases)

    def test_duplicate_fixture_rejects(self):
        with self.assertRaisesRegex(gate.GateFailure, "duplicate"):
            gate.validate_inventory((*gate.CASES, gate.CASES[0]))

    def test_zero_or_duplicate_m2_count_rejects(self):
        for output in (b"L001_CASES=0\n", b"", b"L001_CASES=4\nL001_CASES=4\n"):
            with self.subTest(output=output), self.assertRaises(gate.GateFailure):
                gate.parse_m2_count(output)

    def test_expected_trap_is_not_a_sanitizer_defect(self):
        item = next(item for item in gate.CASES if item["name"] == "empty_oob")
        gate.check_execution(item, 101, b"", item["stderr"])

    def test_sanitizer_report_rejects(self):
        item = gate.CASES[0]
        with self.assertRaisesRegex(gate.GateFailure, "sanitizer report"):
            gate.check_execution(item, 0, b"", b"ERROR: AddressSanitizer: bad access\n")

    def test_wrong_trap_status_rejects(self):
        item = next(item for item in gate.CASES if item["name"] == "empty_oob")
        with self.assertRaisesRegex(gate.GateFailure, "exit"):
            gate.check_execution(item, 0, b"", item["stderr"])


if __name__ == "__main__":
    result = unittest.main(exit=False, verbosity=0).result
    if result.wasSuccessful():
        print(f"L001_CASES={result.testsRun}")
    sys.exit(0 if result.wasSuccessful() else 1)
