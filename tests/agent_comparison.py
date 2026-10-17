#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline equivalence/isolation/report regressions. Never invokes a provider."""
from copy import deepcopy
import ast
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "benchmarks/agent"))
import comparison as runner
import comparison_tasks as tasks
import comparison_io as execution
import xai_adapter as adapter


def answers(language, task):
    value = tasks.sources(language, task)
    if task == "multimodule_i64_refactor":
        return {name: text.replace("value: I32", "value: I64").replace("bench::I32", "bench::I64") for name, text in value.items()}
    if language == "python":
        bodies = {
            "scalar_checked_edges": "def clamp(x: int, low: int, high: int) -> int:\n    return min(high, max(low, x))\ndef checked_step(x: int) -> int | None:\n    return None if x == 127 else x + 1\n",
            "array_even_summary": "from dataclasses import dataclass\n@dataclass(frozen=True)\nclass Summary:\n    count: int\n    sum: int\ndef even_summary(values: list[int]) -> Summary:\n    count, total = 0, 0\n    for v in values:\n        if v % 2 == 0:\n            count += 1\n            total += v\n    return Summary(count, total)\n",
            "sort_first_duplicate": "def first_sorted_index(values: list[int], needle: int) -> int | None:\n    values.sort()\n    lo, hi = 0, len(values)\n    while lo < hi:\n        mid = lo + (hi-lo)//2\n        if values[mid] < needle: lo = mid + 1\n        else: hi = mid\n    return lo if lo < len(values) and values[lo] == needle else None\n",
            "file_text_count": "from support import IoError, read_utf8\ndef text_byte_count(path: str) -> int | IoError:\n    result = read_utf8(path)\n    return result if isinstance(result, IoError) else len(result.encode('utf-8'))\n",
            "repair_last_bounds": "def last_or_zero(values: list[int]) -> int:\n    return values[-1] if values else 0\n",
            "packed_particle_simulation": "from dataclasses import dataclass\n@dataclass\nclass Particle:\n    position: int\n    velocity: int\ndef simulate(steps: int) -> int:\n    particles = [Particle(0, 1), Particle(10, -2)]\n    for step in range(steps):\n        for p in particles: p.position += p.velocity\n    return sum(p.position for p in particles)\n",
        }
        return {"src/task_impl.py": bodies[task]}
    if language == "cpp":
        bodies = {
            "scalar_checked_edges": "inline bench::I64 clamp(bench::I64 x, bench::I64 low, bench::I64 high) { return x < low ? low : x > high ? high : x; }\ninline std::optional<std::int8_t> checked_step(std::int8_t x) { if (x == 127) return std::nullopt; return static_cast<std::int8_t>(x+1); }\n",
            "array_even_summary": "struct Summary { std::size_t count; bench::I64 sum; };\ninline Summary even_summary(const std::vector<bench::I64>& values) { Summary result{0,0}; for (auto v : values) if (v % 2 == 0) { ++result.count; result.sum = bench::checked_add(result.sum, v); } return result; }\n",
            "sort_first_duplicate": "#include <algorithm>\ninline std::optional<std::size_t> first_sorted_index(std::vector<bench::I64>& values, bench::I64 needle) { std::sort(values.begin(),values.end()); std::size_t lo=0,hi=values.size(); while(lo<hi) { auto mid=lo+(hi-lo)/2; if(values.at(mid)<needle) lo=mid+1; else hi=mid; } if(lo<values.size() && values.at(lo)==needle) return lo; return std::nullopt; }\n",
            "file_text_count": "inline bench::Result<std::size_t,bench::IoError> text_byte_count(const std::string& path) { auto result=bench::read_utf8(path); if(auto value=std::get_if<std::string>(&result)) return value->size(); return std::get<bench::IoError>(result); }\n",
            "repair_last_bounds": "inline bench::I64 last_or_zero(const std::vector<bench::I64>& values) { return values.empty() ? 0 : values.at(values.size()-1); }\n",
            "packed_particle_simulation": "struct Particle { bench::I64 position; bench::I64 velocity; };\ninline bench::I64 simulate(std::size_t steps) { std::vector<Particle> particles{{0,1},{10,-2}}; for(std::size_t i=0;i<steps;++i) for(auto& p:particles) p.position=bench::checked_add(p.position,p.velocity); return bench::checked_add(particles.at(0).position,particles.at(1).position); }\n",
        }
        return {"src/task_impl.hpp": '#pragma once\n#include "support.hpp"\n' + bodies[task]}
    bodies = {
        "scalar_checked_edges": "pub fn clamp(x: I64, low: I64, high: I64) -> I64 { if x < low { return low; } if x > high { return high; } return x; }\npub fn checked_step(x: I8) -> Option<I8> { if x == 127 { return None; } return Some(x + 1); }",
        "array_even_summary": "pub record Summary { count: USize, sum: I64 }\npub fn even_summary(values: &Array<I64>) -> Summary { var count: USize = 0; var sum: I64 = 0; for index in 0 .. std.array.len(values) { let v: I64 = values[index]; if (v % 2) == 0 { count = count + 1; sum = sum + v; } } return Summary { count: count, sum: sum }; }",
        "sort_first_duplicate": "pub fn first_sorted_index(values: &mut Array<I64>, needle: I64) -> Option<USize> { std.array.sort(values); let n: USize = std.array.len(values); var lo: USize = 0; var hi: USize = n; while lo < hi { let mid: USize = lo + (hi - lo) / 2; if values[mid] < needle { lo = mid + 1; } else { hi = mid; } } if lo < n && values[lo] == needle { return Some(lo); } return None; }",
        "file_text_count": "pub fn text_byte_count(path: &Text) -> Result<USize, IoError> !{io} { let text: Text = std.fs.read_text(path)?; return Ok(std.text.byte_len(&text)); }",
        "repair_last_bounds": "pub fn last_or_zero(values: &Array<I64>) -> I64 { let n: USize = std.array.len(values); if n == 0 { return 0; } return values[n - 1]; }",
        "packed_particle_simulation": "pub record Particle { position: I64, velocity: I64 }\npub fn simulate(steps: USize) -> I64 { var particles: Array<Particle> = [Particle { position: 0, velocity: 1 }, Particle { position: 10, velocity: -2 }]; for step in 0 .. steps { for index in 0 .. std.array.len(&particles) { let p: Particle = particles[index]; particles[index] = Particle { position: p.position + p.velocity, velocity: p.velocity }; } } return particles[0].position + particles[1].position; }",
    }
    return {"src/task_impl.l001": "module task_impl;\n" + bodies[task] + "\n"}


class ComparisonTests(unittest.TestCase):
    def setUp(self):
        (ROOT / "build").mkdir(exist_ok=True)
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.compiler = Path(os.environ.get("L001_TEST_COMPILER", ROOT / "build/gemini-pilot-local/l001c"))
        guard = patch("urllib.request.OpenerDirector.open", side_effect=AssertionError("offline test attempted network"))
        guard.start()
        self.addCleanup(guard.stop)

    def write(self, directory, sources):
        for name, text in sources.items():
            path = directory / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)

    def test_plan_covers_all_dimensions_once(self):
        items = runner.plan()
        self.assertEqual(len(items), 84)
        self.assertEqual(len({item["id"] for item in items}), 84)
        for language in tasks.LANGUAGES:
            self.assertEqual(sum(item["language"] == language for item in items), 28)
        self.assertEqual({item["seed"] for item in items}, {20261012, 20261013})

    def test_seeded_cases_and_counts(self):
        for task in tasks.TASKS:
            self.assertGreater(tasks.count_cases(task, 20261012), 0)
            self.assertEqual(tasks.cases(task, 20261012), tasks.cases(task, 20261012))

    def test_isolation_hides_host_and_network(self):
        result = execution.probe(self.base)
        self.assertEqual(result["exit_status"], 0)

    def test_isolation_probe_uses_real_temporary_host_fixture(self):
        seen = []

        def observe(directory, command, timeout):
            self.assertEqual(directory, self.base)
            paths = [node.args[0].value for node in ast.walk(ast.parse(command[-1]))
                     if isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute)
                     and node.func.attr == "exists"]
            self.assertEqual(len(paths), 1)
            marker = Path(paths[0])
            self.assertFalse(marker.is_relative_to(self.base))
            self.assertEqual(marker.read_bytes(), b"L001 sandbox isolation sentinel\n")
            seen.append(marker)
            return {"exit_status": 0, "stderr": "", "stdout": json.dumps({
                "net": os.readlink("/proc/self/ns/net") + "-isolated",
                "secret_visible": False, "env": ["PATH", "HOME", "LC_ALL"]})}

        with patch.object(execution, "invoke", side_effect=observe):
            execution.probe(self.base)
        self.assertEqual(len(seen), 1)
        self.assertFalse(seen[0].exists())

    def test_missing_isolation_is_not_host_fallback(self):
        with patch("shutil.which", return_value=None):
            with self.assertRaises(adapter.AdapterError):
                execution.invoke(self.base, ["/usr/bin/true"])

    def test_environment_credentials_are_removed(self):
        with patch.dict(os.environ, {"XAI_API_KEY": "xai-" + "Z"*50}):
            result = execution.invoke(self.base, ["/usr/bin/python3", "-c", "import os; assert 'XAI_API_KEY' not in os.environ"])
        self.assertEqual(result["exit_status"], 0)

    def test_timeout_and_output_limit_reject(self):
        result = execution.invoke(self.base, ["/usr/bin/python3", "-c", "while True: pass"], timeout=.2)
        self.assertTrue(result["timed_out"])
        result = execution.invoke(self.base, ["/usr/bin/python3", "-c", "print('a'*70000)"])
        self.assertTrue(result["output_truncated"])

    def test_early_zero_exit_cannot_fake_positive_cases(self):
        workspace = self.base / "candidate"
        self.write(workspace, {"src/task_impl.py": "import sys\ndef last_or_zero(values):\n    sys.exit(0)\n"})
        result = execution.check("python", "repair_last_bounds", workspace, self.base / "checked", self.compiler, 20261012)
        self.assertFalse(result["passed"])
        self.assertEqual(result["completed_cases"], 0)

    def test_provider_requires_reviewed_inputs(self):
        item = runner.plan()[0]
        self.write(self.base / "candidate", tasks.sources(item["language"], item["task"]))
        settings = {"run_namespace": "a"*64}
        req = runner.request(item, self.base / "candidate", settings, True)
        execution.inputs(req, "fixture-key")
        req["references"][0]["text"] += "private note"
        with self.assertRaises(adapter.AdapterError):
            execution.inputs(req, "fixture-key")

    def test_reference_has_no_hidden_acceptance(self):
        for language in tasks.LANGUAGES:
            reference = tasks.reference(language)
            self.assertNotIn("acceptance/", reference["text"])
            self.assertNotIn("docs/decisions/", reference["text"])

    def test_file_reference_covers_text_and_path_validation(self):
        reference = tasks.reference("l001")["text"]
        self.assertIn("Text does not support indexing", reference)
        self.assertIn("`std.fs.read_text` already rejects embedded-NUL paths", reference)
        self.assertIn("NUL bytes in successfully decoded file contents remain valid Text data", reference)

    def test_local_file_repair_passes_both_profiles(self):
        fixture = ROOT / "benchmarks/agent/repairs/file_text_count/src/task_impl.l001"
        workspace = self.base / "candidate"
        self.write(workspace, {"src/task_impl.l001": fixture.read_text()})
        result = execution.check("l001", "file_text_count", workspace, self.base / "checked", self.compiler, 20261013)
        self.assertTrue(result["passed"], json.dumps(result))
        self.assertEqual([profile["profile"] for profile in result["profiles"]], ["debug", "release"])
        self.assertEqual(result["completed_cases"], 12)

    def test_text_indexing_is_not_enabled_to_accept_failed_submissions(self):
        workspace = self.base / "candidate"
        self.write(workspace, {"src/task_impl.l001": "module task_impl;\n"
                   "pub fn text_byte_count(path: &Text) -> Result<USize, IoError> !{io} {\n"
                   "    let byte = path[0];\n    return Ok(byte);\n}\n"})
        checked = self.base / "checked"
        result = execution.check("l001", "file_text_count", workspace, checked, self.compiler, 20261013)
        self.assertFalse(result["passed"])
        self.assertEqual(result["completed_cases"], 0)
        self.assertIn("indexing requires Array<T>", result["profiles"][0]["build"]["stderr"])
        self.assertRegex(result["profiles"][0]["build"]["stderr"], r"task_impl\.l001:3:[1-9][0-9]*: error")
        self.assertFalse(list((checked / "project").rglob("*.c")))

    def test_reused_context_is_real_and_language_isolated(self):
        prior = self.base / "gemini"
        prior.mkdir()
        runner.store(prior / "budget.json", {"version": 1, "model": adapter.common.MODEL,
                     "limit_micro_usd": adapter.LIMIT, "spent_micro_usd": 0, "blocked": True,
                     "calls": [{"state": "pending", "reserved_micro_usd": 1}]})
        state = self.base / "state"
        captured = []
        item = next(item for item in runner.plan() if item["language"] == "python" and item["context"] == "reused")
        settings = {"model": adapter.MODEL, "budget_micro_usd": adapter.LIMIT, "data_sharing_approved": True,
                    "max_output_tokens": adapter.MAX_OUTPUT, "reasoning_effort": "low", "run_namespace": "a"*64}
        for index in range(2):
            workspace = self.base / ("candidate"+str(index))
            self.write(workspace, tasks.sources("python", item["task"]))
            req = runner.request(item, workspace, settings, index == 0)
            def transport(body, key):
                captured.append(deepcopy(body))
                return {"zero_data_retention_header": "false", "response": {
                    "model": adapter.MODEL, "id": "fixture-"+str(index), "status": "completed",
                    "store": False, "tools": [], "service_tier": "default", "usage": {
                        "cost_in_usd_ticks": 1, "input_tokens": 100, "output_tokens": 20, "total_tokens": 120,
                        "output_tokens_details": {"reasoning_tokens": 1}, "num_server_side_tools_used": 0, "num_sources_used": 0},
                    "output": [{"type": "message", "role": "assistant", "status": "completed", "content": [
                        {"type": "output_text", "text": json.dumps({"files": [{"path": name, "text": text}
                            for name, text in answers("python", item["task"]).items()]})}]}]}}
            adapter.execute(req, state, prior, "fixture-key", transport)
        self.assertEqual(len(captured[0]["input"]), 2)
        self.assertEqual(len(captured[1]["input"]), 4)
        self.assertEqual(captured[1]["input"][2]["role"], "assistant")
        other = dict(item, language="cpp")
        workspace = self.base / "cpp"
        self.write(workspace, tasks.sources("cpp", item["task"]))
        req = runner.request(other, workspace, settings, False)
        with self.assertRaises(adapter.AdapterError):
            adapter.execute(req, state, prior, "fixture-key", transport)
        self.assertEqual(len(captured), 2)

    def test_incomplete_live_report_cannot_pass(self):
        output = self.base / "partial"
        output.mkdir()
        runner.store(output / "setup.json", {"execute_approved": True})
        runner.store(output / "summary.json", {"version": 1, "evidence_kind": "live_xai", "complete": False,
                                              "planned": 84, "completed": 83, "unexecuted": 1})
        with self.assertRaises(adapter.AdapterError):
            runner.validate(output / "summary.json")

    def test_missing_tools_cannot_pass(self):
        output = self.base / "tools"
        output.mkdir()
        runner.store(output / "setup.json", {"execute_approved": True, "model_settings": {
            "model": adapter.MODEL, "budget_micro_usd": adapter.LIMIT}, "tools": {}})
        runner.store(output / "summary.json", {"version": 1, "evidence_kind": "live_xai", "complete": True,
                                              "planned": 84, "completed": 84, "unexecuted": 0, "stop_reason": None})
        with self.assertRaises(adapter.AdapterError):
            runner.validate(output / "summary.json")

    def test_fake_or_missing_report_cannot_pass(self):
        for evidence in ("unrun_dry", "unrun_mock_only", "fake_adapter"):
            output = self.base / evidence
            output.mkdir()
            runner.store(output / "summary.json", {"version": 1, "evidence_kind": evidence, "complete": True})
            runner.store(output / "setup.json", {})
            with self.assertRaises(adapter.AdapterError):
                runner.validate(output / "summary.json")

    def test_dry_run_never_calls_provider(self):
        with tempfile.TemporaryDirectory(prefix="agent-compare-test-", dir=ROOT / "build") as directory:
            output = Path(directory) / "dry"
            with patch.object(adapter, "execute", side_effect=AssertionError("dry network")):
                self.assertEqual(runner.run(output, None), 0)
            summary = json.loads((output / "summary.json").read_text())
            self.assertEqual(summary["planned"], 84)
            self.assertEqual(summary["completed"], 0)
            with self.assertRaises(adapter.AdapterError):
                runner.validate(output / "summary.json")

    def test_timeout_resume_requires_live_explicit_approval(self):
        with tempfile.TemporaryDirectory(prefix="agent-compare-test-", dir=ROOT / "build") as directory:
            output = Path(directory) / "dry"
            with patch.object(adapter, "resume_after_timeout", side_effect=AssertionError("unapproved resume")):
                with self.assertRaises(adapter.AdapterError):
                    runner.run(output, None, resume=True)
                with self.assertRaises(adapter.AdapterError):
                    runner.run(output, self.compiler, execute=True, approve=False, resume=True)
            self.assertFalse(output.exists())


def fixture_test(language, task, positive):
    def test(self):
        workspace = self.base / "candidate"
        self.write(workspace, answers(language, task) if positive else tasks.sources(language, task))
        result = execution.check(language, task, workspace, self.base / "checked", self.compiler, 20261012)
        self.assertEqual(result["passed"], positive, json.dumps(result))
        if positive:
            self.assertEqual(len(result["profiles"]), 2)
            self.assertEqual(result["completed_cases"], tasks.count_cases(task, 20261012)*2)
    return test


for language in tasks.LANGUAGES:
    for task in tasks.TASKS:
        for positive in (True, False):
            setattr(ComparisonTests, f"test_{language}_{task}_{'positive' if positive else 'negative'}", fixture_test(language, task, positive))


if __name__ == "__main__":
    result = unittest.TextTestRunner(verbosity=1).run(unittest.defaultTestLoader.loadTestsFromTestCase(ComparisonTests))
    if result.wasSuccessful() and result.testsRun > 0:
        print(f"L001_CASES={result.testsRun}")
        raise SystemExit(0)
    raise SystemExit(1)
