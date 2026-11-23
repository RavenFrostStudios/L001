#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted offline fixtures; no credential or actual provider access."""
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
import urllib.error
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "benchmarks/agent"))
import xai_adapter as adapter
import xai_pilot as pilot
import gemini_adapter as gemini
import run as harness

KEY = "xai-" + "Z" * 50


class OfflineTransport:
    def __init__(self, sources):
        self.calls = []
        self.response = {"id": "fixture-response", "model": adapter.MODEL, "status": "completed",
                         "store": False, "tools": [], "service_tier": "default", "usage": {
                             "input_tokens": 1000, "output_tokens": 150, "total_tokens": 1150,
                             "output_tokens_details": {"reasoning_tokens": 50},
                             "num_server_side_tools_used": 0, "num_sources_used": 0,
                             "cost_in_usd_ticks": 29000000},
                         "output": [{"type": "reasoning", "encrypted_content": "opaque-fixture"},
                                    {"type": "message", "role": "assistant", "status": "completed", "content": [
                                        {"type": "output_text", "text": json.dumps({"files": [
                                            {"path": name, "text": text} for name, text in sources.items()]})}]}]}

    def __call__(self, body, key):
        self.calls.append(deepcopy(body))
        return {"response": deepcopy(self.response), "zero_data_retention_header": "false"}


class AdapterTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.workspace = self.base / "candidate"
        task = harness.load_tasks(ROOT / "benchmarks/agent/tasks.json")["tasks"][0]
        shutil.copytree(ROOT / task["starter"], self.workspace)
        self.sources = {str(path.relative_to(self.workspace)): path.read_text()
                        for path in (self.workspace / "src").rglob("*.l001")}
        self.request = {"protocol_version": 1, "workspace": str(self.workspace), "task_id": task["id"],
                        "prompt": task["prompt"], "seed": 1, "context_mode": "cold", "session_key": "r1-s1",
                        "references": [{"path": pilot.REFERENCE, "text": (ROOT / pilot.REFERENCE).read_text()}],
                        "model_settings": {"model": adapter.MODEL, "budget_micro_usd": adapter.LIMIT,
                                           "data_sharing_approved": True, "max_output_tokens": adapter.MAX_OUTPUT,
                                           "reasoning_effort": "low"}}
        self.state = self.base / "xai"
        self.prior = self.base / "gemini"
        self.prior.mkdir()
        self.old = {"version": 1, "model": gemini.MODEL, "limit_micro_usd": 5000000,
                    "spent_micro_usd": 2004, "blocked": True, "calls": [
                        {"state": "accounted", "quoted_micro_usd": 2004},
                        {"state": "pending", "reserved_micro_usd": 496023}]}
        gemini.store(self.prior / "budget.json", self.old)
        self.prior_bytes = (self.prior / "budget.json").read_bytes()
        self.transport = OfflineTransport(self.sources)
        no_network = patch("urllib.request.OpenerDirector.open", side_effect=AssertionError("offline test attempted network"))
        no_network.start()
        self.addCleanup(no_network.stop)
        # Pin wall-clock date for offline fixtures to the historical 2026-10-12 review date;
        # production xai_adapter.PRICING_UNTIL remains unchanged and rejects live expired runs.
        class FixedDate(date):
            @classmethod
            def today(cls):
                return cls(2026, 10, 12)
        fixed_date = patch.object(adapter, "date", FixedDate)
        fixed_date.start()
        self.addCleanup(fixed_date.stop)

    def execute(self):
        return adapter.execute(self.request, self.state, self.prior, KEY, self.transport)

    def ledger(self):
        return json.loads((self.state / "budget.json").read_text())

    def rejected(self):
        with self.assertRaises((adapter.AdapterError, ValueError, KeyError, TypeError)):
            self.execute()

    def test_known_cost_and_tokens(self):
        result = self.execute()
        self.assertEqual(result["usage"]["charged_micro_usd"], 2900)
        self.assertEqual(result["usage"]["completion_tokens"], 100)
        self.assertEqual(result["usage"]["reasoning_tokens"], 50)
        self.assertEqual(self.ledger()["spent_micro_usd"], 2900)
        self.assertEqual(self.ledger()["provider_cost_in_usd_ticks"], 29000000)

    def test_legacy_hold_is_preserved(self):
        self.execute()
        self.assertEqual(self.ledger()["gemini_hold"]["total_held_micro_usd"], 498027)
        self.assertEqual(self.ledger()["gemini_hold"]["unresolved_hold_micro_usd"], 496023)
        self.assertEqual((self.prior / "budget.json").read_bytes(), self.prior_bytes)

    def test_only_allowed_payload_no_tools_or_sampling_seed(self):
        self.execute()
        body = self.transport.calls[0]
        text = json.dumps(body)
        for forbidden in (KEY, str(self.workspace), "acceptance/", "docs/decisions/"):
            self.assertNotIn(forbidden, text)
        self.assertEqual(body["tools"], [])
        self.assertFalse(body["store"])
        self.assertEqual(body["max_output_tokens"], 8192)
        self.assertEqual(body["reasoning"], {"effort": "low"})
        self.assertNotIn("seed", body)
        self.assertNotIn("previous_response_id", body)

    def test_retention_is_not_inferred(self):
        result = self.execute()
        self.assertEqual(result["raw"]["zero_data_retention_header"], "false")
        self.assertTrue(result["raw"]["store_false_is_not_zero_data_retention"])

    def test_raw_response_hash(self):
        result = self.execute()
        raw = self.state / result["raw"]["response_path"]
        self.assertEqual(result["raw"]["response_sha256"], hashlib.sha256(raw.read_bytes()).hexdigest())
        self.assertIn("encrypted_content", raw.read_text())
        self.assertNotIn("encrypted_content", json.dumps(result))

    def test_multiple_calls_share_cap(self):
        self.execute()
        self.execute()
        self.assertEqual(self.ledger()["spent_micro_usd"], 5800)
        self.assertEqual(len(self.ledger()["calls"]), 2)

    def test_tick_rounding_is_up(self):
        self.transport.response["usage"]["cost_in_usd_ticks"] = 1
        self.assertEqual(self.execute()["usage"]["charged_micro_usd"], 1)

    def test_configured_cap_and_reasoning_are_reserved(self):
        self.execute()
        self.assertGreater(self.ledger()["calls"][0]["reserved_micro_usd"], 8192 * 2 * 6 + 50000)

    def test_cap_includes_prior_pending(self):
        self.old["calls"][1]["reserved_micro_usd"] = 4899996
        gemini.store(self.prior / "budget.json", self.old)
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_cap_cannot_be_raised(self):
        self.request["model_settings"]["budget_micro_usd"] += 1
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_missing_prior_ledger(self):
        (self.prior / "budget.json").unlink()
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_prior_accounting_cannot_be_reset(self):
        self.execute()
        self.old["spent_micro_usd"] = 0
        self.old["calls"][0]["quoted_micro_usd"] = 0
        gemini.store(self.prior / "budget.json", self.old)
        self.rejected()
        self.assertEqual(len(self.transport.calls), 1)

    def test_unfrozen_prior_cannot_run(self):
        self.old["blocked"] = False
        gemini.store(self.prior / "budget.json", self.old)
        self.rejected()

    def test_invalid_prior_spent(self):
        self.old["spent_micro_usd"] = 1
        gemini.store(self.prior / "budget.json", self.old)
        self.rejected()

    def test_unknown_prior_call_state(self):
        self.old["calls"][1]["state"] = "failed_free"
        gemini.store(self.prior / "budget.json", self.old)
        self.rejected()

    def test_failed_command_freezes_without_retry(self):
        calls = []
        def failed(body, key):
            calls.append(body)
            raise adapter.AdapterError("provider HTTP 503")
        self.transport = failed
        self.rejected()
        self.assertTrue(self.ledger()["blocked"])
        self.assertEqual(self.ledger()["calls"][0]["state"], "pending")
        self.rejected()
        self.assertEqual(len(calls), 1)

    def test_pending_killed_call_cannot_retry(self):
        with adapter.budget(self.state, self.prior) as (path, ledger):
            ledger["calls"].append({"state": "pending", "reserved_micro_usd": 3100000})
            gemini.store(path, ledger)
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def initial_funding_failure(self):
        def failed(body, key):
            raise adapter.AdapterError("provider HTTP 403; no automatic retry")
        self.transport = failed
        self.rejected()
        self.transport = OfflineTransport(self.sources)

    @staticmethod
    def access_probe(key):
        return {"http_status": 200, "reviewed_model_accessible": True, "method": "GET",
                "url": "https://api.x.ai/v1/models", "checked_at": "fixture-time"}

    def test_explicit_funding_resume_keeps_unknown_hold(self):
        self.initial_funding_failure()
        old = (self.state / "budget.json").read_bytes()
        reserved = self.ledger()["calls"][0]["reserved_micro_usd"]
        adapter.resume_after_funding(self.state, self.prior, KEY, True, self.access_probe)
        self.execute()
        ledger = self.ledger()
        self.assertEqual(ledger["calls"][0]["state"], "pending")
        self.assertEqual(ledger["calls"][0]["reserved_micro_usd"], reserved)
        self.assertEqual(ledger["calls"][1]["state"], "accounted")
        self.assertEqual(ledger["spent_micro_usd"], 2900)
        self.assertEqual(ledger["funding_retry"]["prior_budget_sha256"], hashlib.sha256(old).hexdigest())
        self.assertEqual((self.state / "budget-before-funding-retry.json").read_bytes(), old)
        self.assertEqual((self.prior / "budget.json").read_bytes(), self.prior_bytes)

    def test_retry_needs_explicit_approval(self):
        self.initial_funding_failure()
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_funding(self.state, self.prior, KEY, False, self.access_probe)
        self.assertTrue(self.ledger()["blocked"])

    def test_access_failure_cannot_unfreeze(self):
        self.initial_funding_failure()
        def failed(key):
            return {"http_status": 403}
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_funding(self.state, self.prior, KEY, True, failed)
        self.assertTrue(self.ledger()["blocked"])
        self.assertFalse((self.state / "budget-before-funding-retry.json").exists())

    def test_other_provider_failure_cannot_unfreeze(self):
        self.initial_funding_failure()
        ledger = self.ledger()
        ledger["last_error"] = "provider HTTP 503; no automatic retry"
        gemini.store(self.state / "budget.json", ledger)
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_funding(self.state, self.prior, KEY, True, self.access_probe)

    def test_returned_response_needs_account_review(self):
        self.initial_funding_failure()
        (self.state / "response-1.json").write_text("{}")
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_funding(self.state, self.prior, KEY, True, self.access_probe)

    def test_retained_hold_still_limits_retry(self):
        self.initial_funding_failure()
        ledger = self.ledger()
        ledger["calls"][0]["reserved_micro_usd"] = 4400000
        gemini.store(self.state / "budget.json", ledger)
        adapter.resume_after_funding(self.state, self.prior, KEY, True, self.access_probe)
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_new_pending_call_still_freezes(self):
        self.initial_funding_failure()
        adapter.resume_after_funding(self.state, self.prior, KEY, True, self.access_probe)
        ledger = self.ledger()
        ledger["calls"].append({"state": "pending", "reserved_micro_usd": 100000})
        gemini.store(self.state / "budget.json", ledger)
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_retry_approval_is_not_reusable(self):
        self.initial_funding_failure()
        adapter.resume_after_funding(self.state, self.prior, KEY, True, self.access_probe)
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_funding(self.state, self.prior, KEY, True, self.access_probe)

    def timeout_failure(self):
        def failed(body, key):
            raise TimeoutError("fixture timeout")
        self.transport = failed
        with self.assertRaises(TimeoutError):
            self.execute()
        self.transport = OfflineTransport(self.sources)

    def test_explicit_timeout_resume_preserves_paid_cost_and_unknown_hold(self):
        self.execute()
        self.timeout_failure()
        old = (self.state / "budget.json").read_bytes()
        reserved = self.ledger()["calls"][-1]["reserved_micro_usd"]
        audit = adapter.resume_after_timeout(self.state, self.prior, KEY, True, self.access_probe)
        self.execute()
        ledger = self.ledger()
        self.assertEqual(ledger["calls"][1]["state"], "pending")
        self.assertEqual(ledger["calls"][1]["reserved_micro_usd"], reserved)
        self.assertEqual(ledger["spent_micro_usd"], 5800)
        self.assertEqual(ledger["calls"][2]["state"], "accounted")
        self.assertEqual(audit["prior_budget_sha256"], hashlib.sha256(old).hexdigest())
        self.assertEqual((self.state / "budget-before-timeout-resume-2.json").read_bytes(), old)
        self.assertEqual((self.prior / "budget.json").read_bytes(), self.prior_bytes)

    def test_timeout_resume_needs_owner_approval(self):
        self.timeout_failure()
        old = (self.state / "budget.json").read_bytes()
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_timeout(self.state, self.prior, KEY, False, self.access_probe)
        self.assertEqual((self.state / "budget.json").read_bytes(), old)

    def test_timeout_resume_cannot_override_another_failure(self):
        self.initial_funding_failure()
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_timeout(self.state, self.prior, KEY, True, self.access_probe)

    def test_timeout_resume_rejects_returned_response(self):
        self.timeout_failure()
        (self.state / "response-1.json").write_text("{}")
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_timeout(self.state, self.prior, KEY, True, self.access_probe)
        self.assertTrue(self.ledger()["blocked"])

    def test_timeout_resume_checks_all_previous_pending_calls(self):
        self.timeout_failure()
        ledger = self.ledger()
        ledger["calls"].append({"state": "pending", "task": "fixture", "reserved_micro_usd": 1})
        gemini.store(self.state / "budget.json", ledger)
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_timeout(self.state, self.prior, KEY, True, self.access_probe)

    def test_timeout_resume_cannot_reset_known_cost(self):
        self.execute()
        self.timeout_failure()
        ledger = self.ledger()
        ledger["spent_micro_usd"] = 0
        gemini.store(self.state / "budget.json", ledger)
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_timeout(self.state, self.prior, KEY, True, self.access_probe)

    def test_timeout_resume_cannot_exceed_combined_cap(self):
        self.timeout_failure()
        ledger = self.ledger()
        ledger["calls"][-1]["reserved_micro_usd"] = adapter.LIMIT
        gemini.store(self.state / "budget.json", ledger)
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_timeout(self.state, self.prior, KEY, True, self.access_probe)

    def test_timeout_resume_access_failure_preserves_freeze(self):
        self.timeout_failure()
        old = (self.state / "budget.json").read_bytes()
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_timeout(self.state, self.prior, KEY, True, lambda key: {"http_status": 403})
        self.assertEqual((self.state / "budget.json").read_bytes(), old)

    def test_timeout_approval_does_not_allow_automatic_retry(self):
        self.timeout_failure()
        adapter.resume_after_timeout(self.state, self.prior, KEY, True, self.access_probe)
        with self.assertRaises(adapter.AdapterError):
            adapter.resume_after_timeout(self.state, self.prior, KEY, True, self.access_probe)
        self.timeout_failure()
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_fabricated_timeout_flag_without_audit_cannot_run(self):
        self.timeout_failure()
        ledger = self.ledger()
        ledger["calls"][-1].update(timeout_retry_authorized=True, reservation_retained=True)
        ledger["blocked"] = False
        gemini.store(self.state / "budget.json", ledger)
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_missing_charge_freezes_pending(self):
        del self.transport.response["usage"]["cost_in_usd_ticks"]
        self.rejected()
        self.assertTrue(self.ledger()["blocked"])
        self.assertEqual(self.ledger()["calls"][0]["state"], "pending")
        self.assertTrue((self.state / "response-1.json").exists())

    def test_incomplete_retains_charge(self):
        self.transport.response["status"] = "incomplete"
        self.rejected()
        self.assertTrue(self.ledger()["blocked"])
        self.assertEqual(self.ledger()["calls"][0]["state"], "accounted")
        self.assertEqual(self.ledger()["spent_micro_usd"], 2900)

    def test_missing_reasoning_count(self):
        del self.transport.response["usage"]["output_tokens_details"]
        self.rejected()

    def test_bad_total_tokens(self):
        self.transport.response["usage"]["total_tokens"] += 1
        self.rejected()

    def test_reasoning_exceeds_output(self):
        self.transport.response["usage"]["output_tokens_details"]["reasoning_tokens"] = 151
        self.rejected()

    def test_long_context_not_short_priced(self):
        self.transport.response["usage"]["input_tokens"] = 250000
        self.transport.response["usage"]["total_tokens"] = 250150
        self.rejected()

    def test_unexpected_tool_usage(self):
        self.transport.response["usage"]["num_server_side_tools_used"] = 1
        self.rejected()

    def test_missing_tool_accounting(self):
        del self.transport.response["usage"]["num_server_side_tools_used"]
        self.rejected()

    def test_tool_output_rejected(self):
        self.transport.response["output"].append({"type": "function_call", "name": "danger"})
        self.rejected()

    def test_wrong_model(self):
        self.transport.response["model"] = "other-model"
        self.rejected()

    def test_missing_response_identity(self):
        del self.transport.response["id"]
        self.rejected()

    def test_priority_price_not_allowed(self):
        self.transport.response["service_tier"] = "priority"
        self.rejected()

    def test_store_enabled_not_allowed(self):
        self.transport.response["store"] = True
        self.rejected()

    def test_reused_not_mislabeled(self):
        self.request["context_mode"] = "reused"
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_sharing_required(self):
        self.request["model_settings"]["data_sharing_approved"] = False
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_private_reference_cannot_be_sent(self):
        self.request["references"][0]["path"] = "docs/language.md"
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_unreviewed_task_cannot_be_sent(self):
        self.request["prompt"] += " extra instructions"
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_unreviewed_source_cannot_be_sent(self):
        (self.workspace / next(iter(self.sources))).write_text("// private work\n")
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_missing_reference(self):
        self.request["references"] = []
        self.rejected()
        self.assertEqual(self.transport.calls, [])

    def test_unsafe_output_path(self):
        self.transport.response["output"][1]["content"][0]["text"] = '{"files":[{"path":"../escape","text":"bad"}]}'
        self.rejected()
        self.assertFalse((self.base / "escape").exists())
        for name, source in self.sources.items():
            self.assertEqual((self.workspace / name).read_text(), source)

    def test_omitted_files(self):
        self.transport.response["output"][1]["content"][0]["text"] = '{"files":[]}'
        self.rejected()

    def test_concurrent_edit_preserved(self):
        original = self.transport
        def changed(body, key):
            result = original(body, key)
            (self.workspace / next(iter(self.sources))).write_text("// concurrent\n")
            return result
        self.transport = changed
        self.rejected()
        self.assertEqual((self.workspace / next(iter(self.sources))).read_text(), "// concurrent\n")

    def test_output_key_rejected(self):
        self.transport.response["output"][1]["content"][0]["text"] = json.dumps({"files": [
            {"path": name, "text": "// " + KEY} for name in self.sources]})
        self.rejected()
        self.assertNotIn(KEY, (self.state / "response-1.json").read_text())

    def test_unknown_xai_key_redaction(self):
        key = "xai-" + "Q" * 50
        self.assertEqual(harness.redact({"note": key}), {"note": "[REDACTED]"})

    def test_missing_credential(self):
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaises(adapter.AdapterError):
                adapter.credential(self.base / "missing")

    def test_credential_file_is_not_shell(self):
        path = self.base / "key"
        path.write_text("XAI_API_KEY=$(touch bad)\n")
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaises(adapter.AdapterError):
                adapter.credential(path)
        self.assertFalse((self.base / "bad").exists())

    def test_credential_file_loading(self):
        path = self.base / "key"
        path.write_text("# local only\nXAI_API_KEY=" + KEY + "\n")
        with patch.dict(os.environ, {}, clear=True):
            self.assertEqual(adapter.credential(path), KEY)

    def test_header_injection_rejected(self):
        with patch.dict(os.environ, {"XAI_API_KEY": KEY + "\r\nOther: value"}, clear=True):
            with self.assertRaises(adapter.AdapterError):
                adapter.credential()

    def test_transport_uses_fixed_host_and_auth_header(self):
        class Response:
            headers = {"x-zero-data-retention": "false"}
            def __enter__(self):
                return self
            def __exit__(self, *_):
                return False
            def read(self, limit):
                return b'{"id":"fixture"}'
        with patch("urllib.request.OpenerDirector.open", return_value=Response()) as opened:
            result = adapter.http({"model": adapter.MODEL}, KEY)
        request = opened.call_args.args[0]
        self.assertEqual(request.full_url, "https://api.x.ai/v1/responses")
        self.assertNotIn(KEY, request.full_url)
        self.assertEqual(request.get_header("Authorization"), "Bearer " + KEY)
        self.assertEqual(result["zero_data_retention_header"], "false")
        self.assertEqual(opened.call_count, 1)
        self.assertEqual(opened.call_args.kwargs["timeout"], adapter.HTTP_TIMEOUT)

    def test_http_error_does_not_echo_body_or_retry(self):
        error = urllib.error.HTTPError(adapter.API, 403, KEY, {}, None)
        with patch("urllib.request.OpenerDirector.open", side_effect=error) as opened:
            with self.assertRaises(adapter.AdapterError) as raised:
                adapter.http({}, KEY)
        self.assertEqual(opened.call_count, 1)
        self.assertNotIn(KEY, str(raised.exception))
        self.assertIn("HTTP 403", str(raised.exception))

    def test_connection_error_does_not_retry(self):
        with patch("urllib.request.OpenerDirector.open", side_effect=urllib.error.URLError(KEY)) as opened:
            with self.assertRaises(adapter.AdapterError) as raised:
                adapter.http({}, KEY)
        self.assertEqual(opened.call_count, 1)
        self.assertNotIn(KEY, str(raised.exception))

    def test_gemini_cannot_resume_after_switch(self):
        root = self.base / "project"
        switched = root / "build/xai-pilot-state"
        switched.mkdir(parents=True)
        (switched / "budget.json").write_text("{}")
        with patch.object(gemini, "ROOT", root):
            with self.assertRaises(adapter.AdapterError):
                with gemini.budget(root / "build/gemini-pilot-state", {"budget_micro_usd": adapter.LIMIT}):
                    self.fail("old provider resumed independently")

    def test_dry_launcher_no_credentials_or_network(self):
        with tempfile.TemporaryDirectory(prefix="xai-offline-", dir=ROOT / "build") as path:
            output = Path(path) / "dry"
            result = subprocess.run([sys.executable, str(ROOT / "benchmarks/agent/xai_pilot.py"),
                                     "--output", str(output), "--credential-file", str(self.base / "absent")],
                                    capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, result.stderr)
            summary = json.loads((output / "results/summary.json").read_text())
            self.assertEqual(summary["executed_attempts"], 0)
            self.assertEqual(summary["provider_work"], "unrun_no_execute")
            manifest = json.loads((output / "pilot-tasks.json").read_text())
            self.assertTrue(all(task["reference"] == [pilot.REFERENCE] for task in manifest["tasks"]))
            setup = json.loads((output / "pilot-setup.json").read_text())
            self.assertFalse(setup["sharing_approved_for_this_run"])
            self.assertIn("unsupported", setup["sampling_seed"])

    def test_launcher_requires_consent(self):
        with self.assertRaises(adapter.AdapterError):
            pilot.prepare(ROOT / "build/unused-xai-consent-fixture", Path(sys.executable), True,
                          False, self.base / "absent", "scalar_checked_edges")

    def test_launcher_requires_key(self):
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaises(adapter.AdapterError):
                pilot.prepare(ROOT / "build/unused-xai-key-fixture", Path(sys.executable), True,
                              True, self.base / "absent", "scalar_checked_edges")

    def test_expired_pricing_review_rejects(self):
        class ExpiredDate(date):
            @classmethod
            def today(cls):
                return cls(2026, 11, 1)
        with patch.object(adapter, "date", ExpiredDate):
            with self.assertRaisesRegex(adapter.AdapterError, "pricing review expired"):
                self.execute()
        self.assertEqual(self.transport.calls, [])


if __name__ == "__main__":
    result = unittest.TextTestRunner(verbosity=1).run(unittest.defaultTestLoader.loadTestsFromTestCase(AdapterTests))
    if result.wasSuccessful() and result.testsRun > 0:
        print(f"L001_CASES={result.testsRun}")
        raise SystemExit(0)
    raise SystemExit(1)
