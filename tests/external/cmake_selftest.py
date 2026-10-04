#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Fixture-only checks for the phase-6 CMake gate wrapper."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from evidence import DEFAULT_MANIFEST, ROOT, read_json, write_json_atomic


SCRIPT = ROOT / "tests/external/cmake-gcc.sh"
PLAN = ROOT / "tests/external/cmake-gcc.plan.json"
GATE = "l001-cmake-gcc"


class CMakeGateSelfTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.workspace = self.base / "workspace"
        self.workspace.mkdir()
        self.manifest_path = self.base / "evidence/gates-v1.json"
        manifest = read_json(DEFAULT_MANIFEST)
        for gate in manifest["gates"]:
            gate["status"] = "unrun"
        write_json_atomic(self.manifest_path, manifest)
        self.plan_path = self.base / "plan.json"
        self.plan = {
            "version": 1,
            "gateId": GATE,
            "tools": [
                {"name": "CMake", "argv": [sys.executable, "--version"]},
                {"name": "Ninja", "argv": [sys.executable, "--version"]},
            ],
            "commands": [{"argv": [sys.executable, "-c",
                                     "open('compiler.bin', 'wb').write(b'fixture')"],
                          "timeoutSeconds": 10}],
            "artifacts": ["compiler.bin"],
        }

    def invoke(self, staged=False):
        self.plan_path.write_text(json.dumps(self.plan), encoding="utf-8")
        env = os.environ.copy()
        env.update({
            "L001_EVIDENCE_MANIFEST": str(self.manifest_path),
            "L001_EVIDENCE_PLAN": str(self.plan_path),
        })
        if staged:
            env.pop("L001_EVIDENCE_WORKSPACE", None)
            env["L001_CMAKE_STAGE_ROOT"] = str(self.base / "staged")
        else:
            env["L001_EVIDENCE_WORKSPACE"] = str(self.workspace)
        return subprocess.run(["bash", str(SCRIPT)], cwd=ROOT, env=env,
                              capture_output=True, text=True, timeout=20)

    def gate_and_record(self):
        manifest = read_json(self.manifest_path)
        gate = next(item for item in manifest["gates"] if item["id"] == GATE)
        record = read_json(self.manifest_path.parent / gate["recordPath"])
        return gate, record

    def test_plan_covers_all_presets_and_binaries(self):
        plan = read_json(PLAN)
        self.assertEqual(plan["gateId"], GATE)
        self.assertEqual({tool["name"] for tool in plan["tools"]},
                         {"CMake", "Ninja", "GCC", "G++", "Python", "PyYAML"})
        for preset in ("debug", "release", "sanitizer"):
            commands = [item["argv"] for item in plan["commands"]]
            self.assertTrue(any(argv[:3] == ["cmake", "--preset", preset]
                                for argv in commands))
            self.assertIn(["cmake", "--build", "--preset", preset], commands)
            self.assertIn([f"build/{preset}/l001c", "version"], commands)
            self.assertIn(f"build/{preset}/l001c", plan["artifacts"])
            self.assertIn(f"build/{preset}/CMakeCache.txt", plan["artifacts"])
            self.assertIn(f"build/{preset}/compile_commands.json", plan["artifacts"])

    def test_missing_cmake_returns_nonzero_and_unpassed(self):
        self.plan["tools"][0]["argv"] = [str(self.base / "no-cmake"), "--version"]
        result = self.invoke()
        self.assertNotEqual(result.returncode, 0)
        gate, record = self.gate_and_record()
        self.assertEqual(gate["status"], record["status"])
        self.assertEqual(gate["status"], "failed")
        self.assertEqual(record["exitStatus"], 127)

    def test_missing_ninja_returns_nonzero_and_unpassed(self):
        self.plan["tools"][1]["argv"] = [str(self.base / "no-ninja"), "--version"]
        result = self.invoke()
        self.assertNotEqual(result.returncode, 0)
        gate, record = self.gate_and_record()
        self.assertEqual(gate["status"], record["status"])
        self.assertEqual(gate["status"], "failed")
        self.assertEqual(record["exitStatus"], 127)

    def test_failed_build_returns_nonzero_and_unpassed(self):
        self.plan["commands"][0]["argv"] = [sys.executable, "-c", "raise SystemExit(17)"]
        result = self.invoke()
        self.assertNotEqual(result.returncode, 0)
        gate, record = self.gate_and_record()
        self.assertEqual(gate["status"], record["status"])
        self.assertEqual(gate["status"], "failed")
        self.assertEqual(record["exitStatus"], 17)

    def test_fixture_success_does_not_touch_real_manifest(self):
        before = DEFAULT_MANIFEST.read_bytes()
        result = self.invoke()
        self.assertEqual(result.returncode, 0, result.stderr)
        gate, record = self.gate_and_record()
        self.assertEqual(gate["status"], record["status"])
        self.assertEqual(gate["status"], "passed")
        self.assertEqual(DEFAULT_MANIFEST.read_bytes(), before)

    def test_default_run_stages_fresh_source_without_moving_prior_outputs(self):
        result = self.invoke(staged=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        gate, record = self.gate_and_record()
        self.assertEqual(gate["status"], "passed")
        staged = Path(record["environment"]["workspace"])
        self.assertTrue(staged.is_relative_to(self.base / "staged"))
        self.assertTrue((staged / "CMakePresets.json").is_file())
        self.assertTrue((staged / "CMakeLists.txt").is_file())
        self.assertTrue((staged / "compiler/main.cpp").is_file())
        self.assertEqual((staged / "compiler.bin").read_bytes(), b"fixture")

    def test_repeated_run_uses_new_stage_and_stays_passed(self):
        first = self.invoke(staged=True)
        self.assertEqual(first.returncode, 0, first.stderr)
        _, first_record = self.gate_and_record()
        second = self.invoke(staged=True)
        self.assertEqual(second.returncode, 0, second.stderr)
        gate, second_record = self.gate_and_record()
        self.assertEqual(gate["status"], "passed")
        self.assertNotEqual(first_record["environment"]["workspace"],
                            second_record["environment"]["workspace"])


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(CMakeGateSelfTests)
    result = unittest.TextTestRunner(stream=sys.stdout, verbosity=1).run(suite)
    if not result.wasSuccessful():
        sys.exit(1)
    print(f"L001_CASES={result.testsRun}")
