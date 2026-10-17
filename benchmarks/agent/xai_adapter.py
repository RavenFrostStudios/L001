#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""One-shot xAI pilot, with a combined owner cap and unresolved Gemini hold."""
from contextlib import contextmanager
from datetime import date, datetime, timezone
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import time
import urllib.error
import urllib.request
import gemini_adapter as common
from run import redact

ROOT = common.ROOT
MODEL = "grok-4.7"
API = "https://api.x.ai/v1/responses"
LIMIT = 5000000
MAX_OUTPUT = 8192
CONTEXT_LIMIT = 500000
MAX_REQUEST = 32768
HTTP_TIMEOUT = 120
# Reviewed 2026-10-12: $2/M input, $6/M output below 200k input tokens.
# https://docs.x.ai/developers/models/grok-4.7
PRICING_UNTIL = date(2026, 10, 31)
require = common.require
integer = common.integer
AdapterError = common.AdapterError
store = common.store


def credential(path=None):
    value = os.environ.get("XAI_API_KEY", "")
    if not value and path is not None:
        require(not path.is_symlink() and path.is_file(), "local xAI credential file missing")
        require(path.stat().st_size <= 4096, "credential file is oversized")
        lines = [line.strip() for line in path.read_text().splitlines()
                 if line.strip() and not line.lstrip().startswith("#")]
        require(len(lines) == 1 and lines[0].startswith("XAI_API_KEY="),
                "credential file must contain only XAI_API_KEY")
        value = lines[0].split("=", 1)[1].strip()
    require(bool(re.fullmatch(r"[A-Za-z0-9_.-]{20,200}", value)),
            "xAI key missing or malformed; configure it locally")
    return value


def http(body, key):
    request = urllib.request.Request(API, data=json.dumps(body).encode(), method="POST",
                                     headers={"Authorization": "Bearer " + key,
                                              "Content-Type": "application/json"})
    opener = urllib.request.build_opener(common.NoRedirect())
    try:
        with opener.open(request, timeout=HTTP_TIMEOUT) as response:
            raw = response.read(common.MAX_BYTES + 1)
            require(len(raw) <= common.MAX_BYTES, "provider response exceeded size limit")
            return {"response": common.decode(raw),
                    "zero_data_retention_header": response.headers.get("x-zero-data-retention")}
    except urllib.error.HTTPError as error:
        raise AdapterError(f"provider HTTP {error.code}; no automatic retry") from None
    except urllib.error.URLError:
        raise AdapterError("provider connection failed; no automatic retry") from None


def access(key):
    request = urllib.request.Request("https://api.x.ai/v1/models", method="GET",
                                     headers={"Authorization": "Bearer " + key})
    opener = urllib.request.build_opener(common.NoRedirect())
    try:
        with opener.open(request, timeout=20) as response:
            raw = response.read(common.MAX_BYTES + 1)
            require(len(raw) <= common.MAX_BYTES, "account response too large")
            models = common.decode(raw).get("data", [])
            require(response.status == 200 and any(model.get("id") == MODEL for model in models),
                    "reviewed model is not accessible")
            return {"method": "GET", "url": "https://api.x.ai/v1/models",
                    "http_status": 200, "reviewed_model_accessible": True,
                    "checked_at": datetime.now(timezone.utc).isoformat()}
    except urllib.error.HTTPError as error:
        raise AdapterError(f"account access HTTP {error.code}; no automatic retry") from None
    except urllib.error.URLError:
        raise AdapterError("account access connection failed; no automatic retry") from None


def prior_hold(state):
    require(state.is_dir() and not state.is_symlink(), "prior Gemini accounting missing or unsafe")
    path = state / "budget.json"
    lock = state / "budget.lock"
    require(path.is_file() and not path.is_symlink() and not lock.is_symlink(), "prior ledger missing or unsafe")
    with lock.open("a") as stream:
        fcntl.flock(stream, fcntl.LOCK_EX)
        raw = path.read_bytes()
        value = common.decode(raw)
        require(value.get("version") == 1 and value.get("model") == common.MODEL and
                value.get("limit_micro_usd") == LIMIT and value.get("blocked") is True,
                "Gemini must remain frozen under the original cap")
        spent = integer(value.get("spent_micro_usd"), "invalid prior spending")
        calls = value.get("calls")
        require(isinstance(calls, list) and bool(calls), "missing prior calls")
        pending = 0
        accounted = 0
        for call in calls:
            require(isinstance(call, dict) and call.get("state") in ("accounted", "pending"), "unknown prior call state")
            if call["state"] == "pending":
                pending += integer(call.get("reserved_micro_usd"), "invalid prior reservation")
            else:
                accounted += integer(call.get("quoted_micro_usd"), "invalid prior quote")
        require(accounted == spent and spent + pending <= LIMIT, "inconsistent prior budget")
        return {"sha256": hashlib.sha256(raw).hexdigest(), "known_quote_micro_usd": spent,
                "unresolved_hold_micro_usd": pending, "total_held_micro_usd": spent + pending}


@contextmanager
def locked_ledger(state, prior):
    state.mkdir(parents=True, exist_ok=True)
    require(not state.is_symlink() and not (state / "budget.lock").is_symlink(), "unsafe xAI budget directory")
    with (state / "budget.lock").open("a") as stream:
        fcntl.flock(stream, fcntl.LOCK_EX)
        hold = prior_hold(prior)
        path = state / "budget.json"
        require(not path.is_symlink(), "unsafe budget file")
        if path.exists():
            ledger = common.decode(path.read_text())
            require(ledger.get("version") == 1 and ledger.get("model") == MODEL and
                    ledger.get("limit_micro_usd") == LIMIT and ledger.get("gemini_hold") == hold,
                    "existing combined budget differs; do not reset or release holds")
        else:
            ledger = {"version": 1, "model": MODEL, "limit_micro_usd": LIMIT, "gemini_hold": hold,
                      "spent_micro_usd": 0, "provider_cost_in_usd_ticks": 0, "calls": [], "blocked": False}
            store(path, ledger)
        yield path, ledger


def held_pending(ledger):
    return sum(integer(call.get("reserved_micro_usd"), "invalid pending reservation")
               for call in ledger["calls"] if call.get("state") == "pending")


def authorized_pending(ledger, call, index):
    if call.get("state") != "pending" or call.get("reservation_retained") is not True:
        return False
    if index == 0 and call.get("funding_retry_authorized") is True:
        return ledger.get("funding_retry", {}).get("owner_approved") is True
    return call.get("timeout_retry_authorized") is True and any(
        entry.get("owner_approved") is True and entry.get("call_number") == index + 1 and
        entry.get("reserved_micro_usd") == call.get("reserved_micro_usd") and
        entry.get("old_reservation_retained") is True
        for entry in ledger.get("timeout_resumes", []))


def validate_accounting(ledger):
    spent = integer(ledger.get("spent_micro_usd"), "invalid xAI accounting")
    ticks = integer(ledger.get("provider_cost_in_usd_ticks"), "invalid xAI charge accounting")
    calls = ledger.get("calls")
    require(isinstance(calls, list) and all(isinstance(call, dict) and
            call.get("state") in ("accounted", "pending") for call in calls), "invalid xAI calls")
    require(spent + ledger["gemini_hold"]["total_held_micro_usd"] + held_pending(ledger) <= LIMIT,
            "combined cap exceeded")
    accounted = [call for call in calls if call["state"] == "accounted"]
    require(sum(integer(call.get("charged_micro_usd"), "invalid call charge") for call in accounted) == spent and
            sum(integer(call.get("cost_in_usd_ticks"), "invalid call ticks") for call in accounted) == ticks,
            "inconsistent xAI ledger")


@contextmanager
def budget(state, prior):
    with locked_ledger(state, prior) as (path, ledger):
        validate_accounting(ledger)
        require(not ledger.get("blocked") and all(call.get("state") == "accounted" or
                authorized_pending(ledger, call, index) for index, call in enumerate(ledger["calls"])),
                "xAI budget blocked by an unresolved or failed call")
        yield path, ledger


def resume_after_funding(state, prior, key, approved, probe=access):
    require(approved is True, "explicit owner retry approval required")
    with locked_ledger(state, prior) as (path, ledger):
        require(ledger.get("blocked") is True and ledger.get("last_error") == "provider HTTP 403; no automatic retry" and
                ledger.get("spent_micro_usd") == 0 and ledger.get("provider_cost_in_usd_ticks") == 0 and
                len(ledger.get("calls", [])) == 1 and ledger["calls"][0].get("state") == "pending" and
                not ledger.get("funding_retry"), "only the initial unfunded HTTP 403 can be explicitly resumed")
        require(not (state / "response-1.json").exists(), "a returned generation response needs billing review")
        integer(ledger["calls"][0].get("reserved_micro_usd"), "invalid failed-call reservation")
        require(ledger["gemini_hold"]["total_held_micro_usd"] + held_pending(ledger) <= LIMIT, "prior holds exceed cap")
        evidence = probe(key)
        require(evidence.get("http_status") == 200 and evidence.get("reviewed_model_accessible") is True and
                evidence.get("method") == "GET" and evidence.get("url") == "https://api.x.ai/v1/models",
                "account access is not restored")
        snapshot = state / "budget-before-funding-retry.json"
        require(not snapshot.exists() and not snapshot.is_symlink(), "retry evidence already exists")
        original_hash = hashlib.sha256(path.read_bytes()).hexdigest()
        store(snapshot, ledger)
        ledger["funding_retry"] = {"owner_approved": True, "approval_basis": "owner reports API credits added and requests continuation",
                                   "prior_budget_sha256": original_hash, "account_access": evidence,
                                   "old_reservation_retained": True, "old_charge": "unknown, not assumed zero"}
        ledger["calls"][0].update(funding_retry_authorized=True, reservation_retained=True)
        ledger["blocked"] = False
        store(path, ledger)


def resume_after_timeout(state, prior, key, approved, probe=access):
    require(approved is True, "explicit owner timeout-resume approval required")
    with locked_ledger(state, prior) as (path, ledger):
        validate_accounting(ledger)
        calls = ledger["calls"]
        require(ledger.get("blocked") is True and ledger.get("last_error") == "TimeoutError" and
                calls and calls[-1].get("state") == "pending" and
                not calls[-1].get("timeout_retry_authorized"), "only an unreturned timeout can be explicitly resumed")
        number = len(calls)
        response = state / f"response-{number}.json"
        require(not response.exists() and not response.is_symlink(), "a returned response needs billing review")
        require(all(call.get("state") == "accounted" or authorized_pending(ledger, call, index)
                    for index, call in enumerate(calls[:-1])), "another unresolved call lacks owner authorization")
        evidence = probe(key)
        require(evidence.get("http_status") == 200 and evidence.get("reviewed_model_accessible") is True and
                evidence.get("method") == "GET" and evidence.get("url") == "https://api.x.ai/v1/models",
                "account access is unavailable")
        snapshot = state / f"budget-before-timeout-resume-{number}.json"
        require(not snapshot.exists() and not snapshot.is_symlink(), "timeout-resume evidence already exists")
        original_hash = hashlib.sha256(path.read_bytes()).hexdigest()
        store(snapshot, ledger)
        audit = {"owner_approved": True, "call_number": number,
                 "approval_basis": "owner explicitly requests rerun; original cap and all unknown-charge holds retained",
                 "recorded_at": datetime.now(timezone.utc).isoformat(), "prior_budget_sha256": original_hash,
                 "account_access": evidence, "reserved_micro_usd": calls[-1]["reserved_micro_usd"],
                 "old_reservation_retained": True, "old_charge": "unknown, not assumed zero"}
        ledger.setdefault("timeout_resumes", []).append(audit)
        calls[-1].update(timeout_retry_authorized=True, reservation_retained=True)
        ledger["blocked"] = False
        store(path, ledger)
        return audit


def execute(request, state, prior, key, transport=http):
    settings = request.get("model_settings", {})
    require(settings.get("model") == MODEL and settings.get("budget_micro_usd") == LIMIT,
            "model or combined cap differs from approval")
    require(settings.get("data_sharing_approved") is True, "data sharing is not approved")
    require(settings.get("max_output_tokens") == MAX_OUTPUT and settings.get("reasoning_effort") == "low",
            "unreviewed generation settings")
    require(date.today() <= PRICING_UNTIL, "pricing review expired")
    comparison = request.get("comparison_version") == 1
    if comparison:
        from comparison_io import inputs
        workspace, sources, message = inputs(request, key)
    else:
        require(request.get("context_mode") == "cold", "reused context is not implemented for this pilot")
        workspace, sources, message = common.inputs(request, key)
    history_path = None
    history = []
    if comparison and request["context_mode"] == "reused":
        namespace = settings["run_namespace"]
        session = hashlib.sha256((namespace + request["language"] + request["session_key"]).encode()).hexdigest()
        history_path = state / ("comparison-history-" + session + ".json")
    body = {"model": MODEL, "input": [{"role": "system", "content": common.SYSTEM},
                                      {"role": "user", "content": message["parts"][0]["text"]}],
            "max_output_tokens": MAX_OUTPUT, "reasoning": {"effort": "low"},
            "text": {"format": {"type": "json_schema", "name": "l001_files", "strict": True,
                                  "schema": common.SCHEMA}},
            "store": False, "tools": [], "parallel_tool_calls": False,
            "service_tier": "default", "truncation": "disabled"}
    with budget(state, prior) as (path, ledger):
        if history_path and history_path.exists():
            require(not history_path.is_symlink(), "unsafe history path")
            history = common.decode(history_path.read_text())
            require(isinstance(history, list) and all(isinstance(item, dict) and
                    item.get("role") in ("user", "assistant") and isinstance(item.get("content"), str) for item in history),
                    "invalid text history")
        require(bool(request["references"]) or bool(history), "initial context requires reviewed reference")
        body["input"] = [body["input"][0], *history, body["input"][1]]
        body_bytes = len(json.dumps(body).encode())
        require(body_bytes <= MAX_REQUEST, "pilot request exceeds conservative short-context bound")
        # Reserve twice the configured cap, including reasoning, and retain old holds.
        input_bound = body_bytes + 4096
        reservation = input_bound * 2 + MAX_OUTPUT * 2 * 6 + 50000
        require(ledger["spent_micro_usd"] + ledger["gemini_hold"]["total_held_micro_usd"] + held_pending(ledger) + reservation <= LIMIT,
                "combined approved budget cannot cover a conservative reservation")
        call = {"task": request["task_id"], "state": "pending", "reserved_micro_usd": reservation}
        if comparison:
            call.update(language=request["language"], context=request["context_mode"],
                        repeat=request["repeat"], run_namespace=settings["run_namespace"])
        ledger["calls"].append(call)
        store(path, ledger)
        started = time.monotonic()
        try:
            envelope = transport(body, key)
            require(isinstance(envelope, dict) and isinstance(envelope.get("response"), dict), "invalid provider response")
            response = envelope["response"]
            response_path = state / ("response-" + str(len(ledger["calls"])) + ".json")
            require(not response_path.exists() and not response_path.is_symlink(), "provider evidence already exists")
            store(response_path, redact(envelope, key))
            usage = response.get("usage", {})
            ticks = integer(usage.get("cost_in_usd_ticks"), "missing provider-reported charge")
            charged = (ticks + 9999) // 10000
            require(charged <= reservation, "provider charge exceeds reservation; stop and review")
            # Retain known charges even when the response/code is subsequently rejected.
            ledger["spent_micro_usd"] += charged
            ledger["provider_cost_in_usd_ticks"] += ticks
            call.update(state="accounted", charged_micro_usd=charged, cost_in_usd_ticks=ticks)
            prompt = integer(usage.get("input_tokens"), "missing input accounting")
            output = integer(usage.get("output_tokens"), "missing output accounting")
            total = integer(usage.get("total_tokens"), "missing total accounting")
            thoughts = integer(usage.get("output_tokens_details", {}).get("reasoning_tokens"), "missing reasoning accounting")
            require(total == prompt + output and thoughts <= output and prompt <= input_bound and output <= MAX_OUTPUT * 2,
                    "inconsistent or excessive token accounting")
            require(usage.get("num_server_side_tools_used") == 0 and usage.get("num_sources_used") == 0,
                    "unexpected or unknown server tool usage")
            require(response.get("model") == MODEL and isinstance(response.get("id"), str) and bool(response["id"]),
                    "unexpected model or missing response identity")
            require(response.get("status") == "completed" and not response.get("error") and
                    not response.get("incomplete_details"), "provider response failed or truncated")
            require(response.get("store") is False and response.get("tools") == [] and
                    response.get("service_tier") == "default", "provider privacy/tool/pricing settings differ")
            output_items = response.get("output")
            require(isinstance(output_items, list) and bool(output_items) and
                    all(isinstance(item, dict) and item.get("type") in ("message", "reasoning") for item in output_items),
                    "provider tool/non-text output rejected")
            messages = [item for item in output_items if item["type"] == "message"]
            require(len(messages) == 1 and messages[0].get("role") == "assistant" and
                    messages[0].get("status") == "completed", "invalid assistant output")
            content = messages[0].get("content")
            require(isinstance(content, list) and bool(content) and
                    all(item.get("type") == "output_text" and isinstance(item.get("text"), str) for item in content),
                    "refusal or non-text assistant content rejected")
            generated_text = "".join(item["text"] for item in content)
            require(key not in generated_text, "credential-bearing provider output rejected")
            generated = common.validate_files(generated_text, sources)
            for name, original in sources.items():
                file = workspace / name
                require(not file.is_symlink() and file.read_text() == original, "candidate changed concurrently")
            for name, text in generated.items():
                (workspace / name).write_text(text)
            if history_path:
                require(not history_path.is_symlink(), "unsafe history output")
                store(history_path, history + [{"role": "user", "content": message["parts"][0]["text"]},
                                              {"role": "assistant", "content": generated_text}])
            store(path, ledger)
        except Exception as error:
            ledger["blocked"] = True
            ledger["last_error"] = redact(str(error) if isinstance(error, AdapterError) else type(error).__name__, key)
            store(path, ledger)
            raise
    return {"protocol_version": 1, "status": "completed",
            "usage": {"prompt_tokens": prompt, "completion_tokens": output - thoughts,
                      "reasoning_tokens": thoughts, "tool_calls": 0, "tool_time_ms": 0,
                      "provider_cost_in_usd_ticks": ticks, "charged_micro_usd": charged},
            "raw": {"provider": "xAI Responses API", "model": response["model"], "response_id": response["id"],
                    "usage": usage, "provider_wall_ms": round((time.monotonic() - started) * 1000),
                    "response_path": str(response_path.relative_to(state)),
                    "response_sha256": hashlib.sha256(response_path.read_bytes()).hexdigest(),
                    "zero_data_retention_header": envelope.get("zero_data_retention_header"),
                    "store_false_is_not_zero_data_retention": True,
                    "sampling_seed": "unsupported; harness seed selects the run only",
                    "cost_note": "provider-reported charge, not an independently observed invoice",
                    "context_mode": request["context_mode"], "history_messages": len(history),
                    "history_policy": "text-only reuse; encrypted reasoning not forwarded",
                    "gemini_hold": ledger["gemini_hold"],
                    "combined_limit_micro_usd": LIMIT}}


def main():
    try:
        raw = sys.stdin.buffer.read(common.MAX_BYTES + 1)
        require(len(raw) <= common.MAX_BYTES, "adapter request too large")
        key = credential()
        state = os.environ.get("L001_XAI_STATE")
        prior = os.environ.get("L001_GEMINI_STATE")
        require(bool(state) and bool(prior), "private combined accounting not configured")
        result = execute(common.decode(raw), Path(state), Path(prior), key)
        print(json.dumps(redact(result, key)))
        return 0
    except Exception:
        print(json.dumps({"protocol_version": 1, "status": "failed", "raw": {
            "error": "xAI adapter stopped; inspect private accounting/configuration. No automatic retry."}}))
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
