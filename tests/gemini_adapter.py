#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline provider transport fixtures only; never a real-agent evidence gate."""
from copy import deepcopy
from datetime import date
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "benchmarks/agent"))
import gemini_adapter as adapter
import gemini_pilot as pilot
import run as harness

KEY = "AIza" + "Z" * 35  # Invented fixture, never sent to Google.


class OfflineTransport:
    def __init__(self, sources):
        self.calls = []
        self.preflight = {"totalTokens": 1000}
        self.response = {"modelVersion": adapter.MODEL,
                         "usageMetadata": {"promptTokenCount": 1100, "candidatesTokenCount": 100,
                                           "thoughtsTokenCount": 50},
                         "candidates": [{"finishReason": "STOP", "content": {
                             "role": "model", "parts": [{"text": json.dumps({"files": [
                                 {"path": name, "text": body} for name, body in sources.items()]})}]}}]}

    def __call__(self, method, suffix, body, key):
        self.calls.append((method, suffix, deepcopy(body)))
        if suffix.endswith(":countTokens"):
            return deepcopy(self.preflight)
        return deepcopy(self.response)


class AdapterTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.workspace = self.base / "candidate"
        task = harness.load_tasks(ROOT / "benchmarks/agent/tasks.json")["tasks"][0]
        shutil.copytree(ROOT / task["starter"], self.workspace)
        self.sources = {str(p.relative_to(self.workspace)): p.read_text()
                        for p in (self.workspace / "src").rglob("*.l001")}
        self.request = {"protocol_version": 1, "workspace": str(self.workspace), "task_id": task["id"],
                        "prompt": task["prompt"], "seed": 1, "context_mode": "cold", "session_key": "r1-s1",
                        "references": [{"path": pilot.REFERENCE, "text": (ROOT / pilot.REFERENCE).read_text()}],
                        "model_settings": {"model": adapter.MODEL, "budget_micro_usd": 5000000,
                                           "data_sharing_approved": True, "max_output_tokens": 8192,
                                           "temperature": 0, "run_namespace": "a" * 64}}
        self.state = self.base / "state"
        self.transport = OfflineTransport(self.sources)
        # A fixture accidentally using the real transport must fail before any I/O.
        no_network = patch("urllib.request.OpenerDirector.open", side_effect=AssertionError("offline suite attempted network"))
        no_network.start()
        self.addCleanup(no_network.stop)
        # Pin wall-clock date for offline fixtures to the historical 2026-10-12 review date;
        # production gemini_adapter.PRICING_UNTIL remains unchanged and rejects live expired runs.
        class FixedDate(date):
            @classmethod
            def today(cls):
                return cls(2026, 10, 12)
        fixed_date = patch.object(adapter, "date", FixedDate)
        fixed_date.start()
        self.addCleanup(fixed_date.stop)

    def execute(self):
        return adapter.execute(self.request, self.state, KEY, self.transport)

    def ledger(self):
        return json.loads((self.state / "budget.json").read_text())

    def rejected(self):
        with self.assertRaises((adapter.AdapterError, ValueError, KeyError, TypeError)):
            self.execute()

    def test_complete_accounting(self):
        result = self.execute()
        self.assertEqual(result["usage"]["quoted_cost_micro_usd"], adapter.cost(1100, 150))
        self.assertEqual(result["usage"]["reasoning_tokens"], 50)
        self.assertEqual(self.ledger()["calls"][0]["state"], "accounted")
        self.assertEqual(self.ledger()["spent_micro_usd"], adapter.cost(1100, 150))
        self.assertTrue((self.state / "response-1.json").is_file())

    def test_only_allowed_payload(self):
        self.execute()
        body = self.transport.calls[1][2]
        self.assertNotIn(KEY, json.dumps(body))
        self.assertNotIn(str(self.workspace), json.dumps(body))
        self.assertNotIn("acceptance/", json.dumps(body))
        self.assertNotIn("docs/decisions/", json.dumps(body))
        self.assertNotIn("tools", body)
        self.assertEqual(body["generationConfig"]["seed"], 1)

    def test_sharing_required(self):
        self.request["model_settings"]["data_sharing_approved"] = False
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_cap_above_approval(self):
        self.request["model_settings"]["budget_micro_usd"] = 5000001
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_reservation_blocks_generation(self):
        self.request["model_settings"]["budget_micro_usd"] = 1
        self.rejected()
        self.assertEqual(len(self.transport.calls), 1)
        self.assertEqual(self.ledger()["spent_micro_usd"], 0)

    def test_shared_cap_across_sessions(self):
        self.execute()
        self.request["session_key"] = "different"
        self.execute()
        self.assertEqual(len(self.ledger()["calls"]), 2)
        self.assertEqual(self.ledger()["spent_micro_usd"], adapter.cost(1100, 150) * 2)

    def test_cap_cannot_be_reconfigured(self):
        self.execute()
        self.request["model_settings"]["budget_micro_usd"] -= 1
        self.rejected()
        self.assertEqual(len(self.transport.calls), 2)

    def test_missing_usage_freezes(self):
        del self.transport.response["usageMetadata"]
        self.rejected()
        self.assertTrue(self.ledger()["blocked"])
        self.assertEqual(self.ledger()["calls"][0]["state"], "pending")
        self.rejected()
        self.assertEqual(len(self.transport.calls), 2)

    def test_preflight_failure_freezes(self):
        def failed(*_):
            raise adapter.AdapterError("provider HTTP 429")
        self.transport = failed
        self.rejected()
        self.assertTrue(self.ledger()["blocked"])
        self.assertEqual(self.ledger()["calls"], [])

    def test_missing_preflight_count_freezes(self):
        self.transport.preflight = {}
        self.rejected()
        self.assertTrue(self.ledger()["blocked"])
        self.assertEqual(len(self.transport.calls), 1)

    def test_killed_pending_call_blocks_retry(self):
        with adapter.budget(self.state, self.request["model_settings"]) as (path, ledger):
            adapter.reserve(ledger, 1000000, "fixture")
            adapter.store(path, ledger)
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_failed_output_keeps_known_cost(self):
        self.transport.response["candidates"][0]["finishReason"] = "MAX_TOKENS"
        self.rejected()
        self.assertTrue(self.ledger()["blocked"])
        self.assertEqual(self.ledger()["spent_micro_usd"], adapter.cost(1100, 150))
        self.assertTrue((self.state / "response-1.json").exists())

    def test_missing_model_version(self):
        del self.transport.response["modelVersion"]
        self.rejected()
        self.assertTrue(self.ledger()["blocked"])

    def test_unexpected_tool_usage(self):
        self.transport.response["usageMetadata"]["toolUsePromptTokenCount"] = 10
        self.rejected()

    def test_tool_content_rejected(self):
        self.transport.response["candidates"][0]["content"]["parts"].append({"functionCall": {"name": "dangerous"}})
        self.rejected()
        self.assertTrue(self.ledger()["blocked"])

    def test_output_bound(self):
        self.transport.response["usageMetadata"]["candidatesTokenCount"] = 200000
        self.rejected()

    def test_unknown_model_no_call(self):
        self.request["model_settings"]["model"] = "different-model"
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_unreviewed_reference_no_call(self):
        self.request["references"][0]["path"] = "docs/reference.md"
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_unreviewed_prompt_no_call(self):
        self.request["prompt"] += " extra instructions"
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_unreviewed_source_no_call(self):
        (self.workspace / next(iter(self.sources))).write_text("// unreviewed\n")
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_initial_reference_required(self):
        self.request["references"] = []
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_reused_history_is_real(self):
        self.request["context_mode"] = "reused"
        self.execute()
        self.request["references"] = []
        self.execute()
        self.assertEqual(len(self.transport.calls[3][2]["contents"]), 3)

    def test_cold_history_is_not_reused(self):
        self.execute()
        self.execute()
        self.assertEqual(len(self.transport.calls[3][2]["contents"]), 1)

    def test_new_run_namespace_isolated(self):
        self.request["context_mode"] = "reused"
        self.execute()
        self.request["model_settings"]["run_namespace"] = "b" * 64
        self.request["references"] = []
        self.rejected()
        self.assertEqual(len(self.transport.calls), 2)

    def test_outside_file_rejected_without_writes(self):
        self.transport.response["candidates"][0]["content"]["parts"][0]["text"] = json.dumps({"files": [{"path": "../escape", "text": "bad"}]})
        self.rejected()
        for name, original in self.sources.items():
            self.assertEqual((self.workspace / name).read_text(), original)
        self.assertFalse((self.base / "escape").exists())

    def test_omitted_file_rejected(self):
        with self.assertRaises(adapter.AdapterError):
            adapter.validate_files('{"files": []}', self.sources)

    def test_duplicate_file_rejected(self):
        item = {"path": next(iter(self.sources)), "text": "body"}
        with self.assertRaises(adapter.AdapterError):
            adapter.validate_files(json.dumps({"files": [item, item]}), self.sources)

    def test_symlinks_rejected(self):
        (self.workspace / "src/evil.l001").symlink_to(self.base / "secret")
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_concurrent_change_rejected(self):
        original_transport = self.transport
        def changed(method, suffix, body, key):
            response = original_transport(method, suffix, body, key)
            if suffix.endswith(":generateContent"):
                (self.workspace / next(iter(self.sources))).write_text("// concurrent change\n")
            return response
        self.transport = changed
        self.rejected()
        self.assertEqual((self.workspace / next(iter(self.sources))).read_text(), "// concurrent change\n")

    def test_key_redaction_in_saved_response(self):
        self.transport.response["provider_note"] = KEY
        self.execute()
        self.assertNotIn(KEY, (self.state / "response-1.json").read_text())

    def test_unknown_google_key_redaction(self):
        other = "AIza" + "X" * 35
        self.assertEqual(harness.redact({"note": other})["note"], "[REDACTED]")

    def test_key_in_generated_source_rejected(self):
        name = next(iter(self.sources))
        text = json.dumps({"files": [{"path": name, "text": "// " + KEY}]})
        with self.assertRaises(adapter.AdapterError):
            adapter.validate_files(text, self.sources)

    def test_missing_credential_safe(self):
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaises(adapter.AdapterError) as error:
                adapter.credential(self.base / "missing")
        self.assertNotIn(KEY, str(error.exception))

    def test_credential_file_is_data_not_shell(self):
        path = self.base / "key"
        path.write_text("GEMINI_API_KEY=$(touch bad)\n")
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaises(adapter.AdapterError):
                adapter.credential(path)
        self.assertFalse((self.base / "bad").exists())

    def test_credential_loading(self):
        path = self.base / "key"
        path.write_text("# local fixture\nGEMINI_API_KEY=" + KEY + "\n")
        with patch.dict(os.environ, {}, clear=True):
            self.assertEqual(adapter.credential(path), KEY)

    def test_authorization_key_loading(self):
        key = "AQ." + "Z" * 50
        path = self.base / "key"
        path.write_text("GEMINI_API_KEY=" + key + "\n")
        with patch.dict(os.environ, {}, clear=True):
            self.assertEqual(adapter.credential(path), key)
        with patch.dict(os.environ, {"GEMINI_API_KEY": key}, clear=True):
            self.assertEqual(adapter.credential(), key)

    def test_authorization_key_redaction(self):
        key = "AQ." + "Z" * 50
        self.assertEqual(harness.redact({"note": key}), {"note": "[REDACTED]"})
        self.assertTrue(adapter.GOOGLE_KEY.search(key))

    def test_authorization_key_in_generated_source_rejected(self):
        key = "AQ." + "Z" * 50
        name = next(iter(self.sources))
        text = json.dumps({"files": [{"path": name, "text": "// " + key}]})
        with self.assertRaises(adapter.AdapterError):
            adapter.validate_files(text, self.sources)

    def test_credential_header_injection_rejected(self):
        with patch.dict(os.environ, {"GEMINI_API_KEY": "AQ." + "Z" * 50 + "\r\nOther: value"}, clear=True):
            with self.assertRaises(adapter.AdapterError):
                adapter.credential()

    def test_redirect_rejected(self):
        with self.assertRaises(adapter.AdapterError):
            adapter.NoRedirect().redirect_request(None, None, 302, "redirect", {}, "https://other.invalid")

    def test_nonfinite_json_rejected(self):
        with self.assertRaises(adapter.AdapterError):
            adapter.decode('{"amount": NaN}')

    def test_integer_cost_rounds_up(self):
        self.assertEqual(adapter.cost(1, 0), 1)
        self.assertEqual(adapter.cost(0, 1), 4)
        self.assertEqual(adapter.cost(1000000, 1000000), 4500000)

    def test_dry_launcher_no_credentials_or_network(self):
        with tempfile.TemporaryDirectory(prefix="gemini-offline-", dir=ROOT / "build") as path:
            output = Path(path) / "dry"
            result = subprocess.run([sys.executable, str(ROOT / "benchmarks/agent/gemini_pilot.py"),
                                     "--output", str(output), "--credential-file", str(self.base / "absent")],
                                    capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, result.stderr)
            report = json.loads((output / "results/summary.json").read_text())
            self.assertEqual(report["provider_work"], "unrun_no_execute")
            self.assertEqual(report["executed_attempts"], 0)
            manifest = json.loads((output / "pilot-tasks.json").read_text())
            self.assertTrue(all(t["reference"] == [pilot.REFERENCE] for t in manifest["tasks"]))
            setup = json.loads((output / "pilot-setup.json").read_text())
            self.assertFalse(setup["sharing_approved_for_this_run"])
            self.assertEqual(setup["inputs_sha256"][pilot.REFERENCE], hashlib.sha256((ROOT / pilot.REFERENCE).read_bytes()).hexdigest())

    def test_execute_launcher_requires_consent(self):
        with self.assertRaises(adapter.AdapterError):
            pilot.prepare(ROOT / "build/unused-consent-fixture", Path(sys.executable), True,
                          False, self.base / "absent", "scalar_checked_edges")

    def test_batch_stops_after_first_adapter_failure(self):
        output = self.base / "stopped"
        result = subprocess.run([sys.executable, str(ROOT / "benchmarks/agent/run.py"),
                                 "--output", str(output), "--contexts", "cold", "--seeds", "2",
                                 "--execute", "--local-adapter", "--stop-on-adapter-failure",
                                 "--compiler", sys.executable, "--adapter-command", sys.executable,
                                 "--adapter-arg", str(ROOT / "benchmarks/agent/fake_adapter.py")],
                                capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads((output / "summary.json").read_text())
        self.assertEqual(report["provider_work"], "unrun_mock_only")
        self.assertEqual(report["executed_attempts"], 1)
        self.assertEqual(report["planned_attempts"], 7)
        self.assertEqual(report["unexecuted_attempts"], 6)
        self.assertEqual(report["stop_reason"], "adapter_failed")
        self.assertEqual(report["counts"]["adapter_failed"], 1)

    def test_execute_launcher_requires_key(self):
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaises(adapter.AdapterError):
                pilot.prepare(ROOT / "build/unused-key-fixture", Path(sys.executable), True,
                              True, self.base / "absent", "scalar_checked_edges")

    def test_expired_pricing_review_rejects(self):
        class ExpiredDate(date):
            @classmethod
            def today(cls):
                return cls(2027, 1, 1)
        with patch.object(adapter, "date", ExpiredDate):
            with self.assertRaisesRegex(adapter.AdapterError, "reviewed pricing expired"):
                self.execute()
        self.assertEqual(self.transport.calls, [])


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(AdapterTests)
    result = unittest.TextTestRunner(verbosity=1).run(suite)
    if result.wasSuccessful() and result.testsRun > 0:
        print(f"L001_CASES={result.testsRun}")
        raise SystemExit(0)
    raise SystemExit(1)
