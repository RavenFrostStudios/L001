#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline fail-closed checks for the full native runtime gate."""

import copy
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import runtime_measurements as gate


CASE = {"id": "accum_tiny", "workload": "checked_accumulation",
        "input": {"n": 9, "seed": 7}}
EXPECTED = gate.calculate(CASE["workload"], CASE["input"])


def valid_sample():
    data = f"{EXPECTED['sum']}\n{EXPECTED['count']}\n".encode()
    return {"status": "passed", "exitStatus": 0, "wallNs": 12345,
            "rssKiB": 321, "argv": ["/usr/bin/time", "native-program"],
            "stderr": gate.output(b""), "stdout": gate.output(data),
            "observedChecksum": gate.checksum(EXPECTED)}


class RuntimeMeasurementTests(unittest.TestCase):
    def test_valid_native_sample(self):
        gate.validate_sample(CASE, EXPECTED, valid_sample())

    def test_mismatched_output_rejects(self):
        sample = valid_sample()
        sample["stdout"] = gate.output(b"0\n9\n")
        with self.assertRaisesRegex(gate.GateFailure, "output mismatch"):
            gate.validate_sample(CASE, EXPECTED, sample)

    def test_fabricated_checksum_rejects(self):
        sample = valid_sample()
        sample["observedChecksum"] = "0" * 64
        with self.assertRaisesRegex(gate.GateFailure, "checksum mismatch"):
            gate.validate_sample(CASE, EXPECTED, sample)

    def test_missing_memory_measurement_rejects(self):
        sample = valid_sample()
        sample["rssKiB"] = None
        with self.assertRaisesRegex(gate.GateFailure, "RSS"):
            gate.validate_sample(CASE, EXPECTED, sample)

    def test_zero_memory_measurement_rejects(self):
        sample = valid_sample()
        sample["rssKiB"] = 0
        with self.assertRaisesRegex(gate.GateFailure, "RSS"):
            gate.validate_sample(CASE, EXPECTED, sample)

    def test_failed_native_command_rejects(self):
        sample = valid_sample()
        sample["exitStatus"] = 1
        with self.assertRaisesRegex(gate.GateFailure, "failed or fabricated"):
            gate.validate_sample(CASE, EXPECTED, sample)

    def test_fake_candidate_kind_rejects(self):
        with tempfile.TemporaryDirectory() as directory:
            artifact = {"kind": "fake_adapter", "sourcePath": "fake.py"}
            Path(directory, "fake.py").write_text("print('oracle')\n")
            with self.assertRaisesRegex(gate.GateFailure, "fake candidate"):
                gate.validate_native_source(CASE, "l001", artifact, Path(directory))

    def test_replaced_native_source_rejects(self):
        with tempfile.TemporaryDirectory() as directory:
            artifact = {"kind": "l001_generated_c17", "sourcePath": "fake.l001"}
            Path(directory, "fake.l001").write_text("fn main() -> I32 { return 0; }\n")
            with self.assertRaisesRegex(gate.GateFailure, "source does not match"):
                gate.validate_native_source(CASE, "l001", artifact, Path(directory))

    def test_missing_host_metadata_rejects(self):
        report = {"version": 1, "gateId": "l001-runtime-measurements",
                  "status": "passed", "resultClass": "raw_measurements_only",
                  "claims": [], "parameters": {"warmups": 1, "repeats": 3},
                  "environment": {}}
        with self.assertRaisesRegex(gate.GateFailure, "environment missing"):
            gate.validate_report(report, [], [CASE])

    def test_fake_smoke_status_rejects(self):
        report = {"version": 1, "gateId": "l001-runtime-measurements",
                  "status": "unrun_no_execute"}
        with self.assertRaisesRegex(gate.GateFailure, "not a passed gate"):
            gate.validate_report(report, [], [CASE])


if __name__ == "__main__":
    result = unittest.main(exit=False, verbosity=0).result
    if result.wasSuccessful():
        print(f"L001_CASES={result.testsRun}")
    sys.exit(0 if result.wasSuccessful() else 1)
