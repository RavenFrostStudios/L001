#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Real-provider output-equivalence comparison; no provider call without opt-in."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import platform
import random
import shutil
import statistics
import subprocess
import sys
import time
import comparison_tasks as tasks
import comparison_io as execution
import xai_adapter as adapter
from run import redact

ROOT = tasks.ROOT
STATE = ROOT / "build/xai-pilot-state"
PRIOR = ROOT / "build/gemini-pilot-state"
FILES = ("comparison.py", "comparison_io.py", "comparison_tasks.py", "xai_adapter.py", "gemini_adapter.py", "run.py")


def hashed(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def store(path, value, key=None):
    path.parent.mkdir(parents=True, exist_ok=True)
    adapter.store(path, redact(value, key))


def plan():
    items = []
    for repeat in (1, 2):
        seed = 20261011 + repeat
        order = list(tasks.TASKS)
        random.Random(seed).shuffle(order)
        languages = tasks.LANGUAGES[repeat-1:] + tasks.LANGUAGES[:repeat-1]
        for context in ("cold", "reused"):
            for language in languages:
                for task in order:
                    items.append({"id": f"r{repeat}-s{seed}-{context}-{language}-{task}", "repeat": repeat,
                                  "seed": seed, "context": context, "language": language, "task": task})
    return items


def version(command):
    result = subprocess.run(command, capture_output=True, text=True, timeout=10, check=False,
                            env={"PATH": "/usr/bin"})
    adapter.require(result.returncode == 0 and bool(result.stdout.strip()), "required tool/version unavailable")
    return {"argv": command, "exit_status": result.returncode, "stdout": result.stdout[:4096], "stderr": result.stderr[:4096]}


def request(item, workspace, settings, initial):
    return {"protocol_version": 1, "comparison_version": 1, "language": item["language"],
            "task_id": item["task"], "prompt": tasks.prompt(item["language"], item["task"]),
            "workspace": str(workspace), "seed": item["seed"], "repeat": item["repeat"],
            "context_mode": item["context"], "session_key": str(item["repeat"]) + "-" + str(item["seed"]),
            "references": [tasks.reference(item["language"])] if initial or item["context"] == "cold" else [],
            "model_settings": settings}


def run(output, compiler, execute=False, approve=False, key_file=ROOT / ".env.xai", resume=False):
    output = output.resolve()
    adapter.require(output.is_relative_to(ROOT / "build") and not output.exists(), "use a new project build/ output")
    adapter.require(not execute or approve, "explicit provider/data-sharing approval required")
    adapter.require(not resume or (execute and approve), "timeout resume requires explicit execution/sharing approval")
    key = None
    if execute:
        adapter.require(compiler and compiler.is_file(), "built L001 compiler required")
        key = adapter.credential(key_file)
        if resume:
            adapter.resume_after_timeout(STATE, PRIOR, key, approved=True)
        with adapter.budget(STATE, PRIOR):
            pass
    output.mkdir(parents=True)
    items = plan()
    settings = {"model": adapter.MODEL, "budget_micro_usd": adapter.LIMIT,
                "data_sharing_approved": bool(execute and approve), "max_output_tokens": adapter.MAX_OUTPUT,
                "reasoning_effort": "low", "run_namespace": hashlib.sha256(str(output).encode()).hexdigest()}
    setup = {"version": 1, "recorded_at": datetime.now(timezone.utc).isoformat(),
             "execute_approved": bool(execute and approve), "provider": "xAI", "model_settings": settings,
             "platform": platform.platform(), "host": platform.node(), "python": platform.python_version(),
             "fixture_seeds": [20261012, 20261013], "repeats": 2, "contexts": ["cold", "reused"],
             "languages": list(tasks.LANGUAGES), "tasks": list(tasks.TASKS),
             "sampling_seed": "unsupported by this adapter; fixed fixture/order seeds only",
             "context_policy": "cold full reference; reused prior user/assistant text within language/repeat; no hidden feedback or encrypted reasoning reuse",
             "cost_policy": "same $5 cap, previous Gemini and xAI unresolved holds retained; stop before a reservation would exceed it",
             "familiarity_note": "models have prior Python/C++ exposure; supplied reference lengths and actual token costs are reported, not assumed equal",
             "guarantees_note": "equivalent test outputs on bounded inputs, not equivalent static/overflow/ownership guarantees",
             "provider_socket_timeout_seconds": adapter.HTTP_TIMEOUT,
             "tools": {}, "input_snapshots": {}}
    for name in FILES:
        path = ROOT / "benchmarks/agent" / name
        snapshot = output / "inputs" / name
        snapshot.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, snapshot)
        setup["input_snapshots"][str(snapshot.relative_to(output))] = hashed(snapshot)
    snapshot = output / "inputs/public-reference.md"
    shutil.copyfile(ROOT / "benchmarks/agent/public-reference.md", snapshot)
    setup["input_snapshots"][str(snapshot.relative_to(output))] = hashed(snapshot)
    if execute:
        for name, command in (("gcc", ["gcc", "--version"]), ("g++", ["g++", "--version"]),
                              ("bubblewrap", ["bwrap", "--version"]), ("python", [sys.executable, "--version"])):
            setup["tools"][name] = version(command)
        setup["compiler_sha256"] = hashed(compiler)
        setup["isolation_probe"] = execution.probe(output)
        setup["budget_before"] = json.loads((STATE / "budget.json").read_text())
    store(output / "setup.json", setup)
    store(output / "plan.json", {"version": 1, "items": items})
    completed, initialized = [], set()
    stop = None
    if execute:
        for item in items:
            workspace = output / "workspaces" / item["id"]
            started = time.monotonic()
            for name, text in tasks.sources(item["language"], item["task"]).items():
                path = workspace / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text)
            setup_ms = round((time.monotonic() - started) * 1000)
            session = (item["language"], item["repeat"], item["context"])
            request_started = time.monotonic()
            payload = request(item, workspace, settings, session not in initialized)
            reference_ms = round((time.monotonic() - request_started) * 1000)
            raw = {"version": 1, "evidence_kind": "live_xai", "item": item, "request": payload,
                   "status": "adapter_failed", "response": None, "acceptance": None,
                   "accounting": {"setup_ms": setup_ms, "reference_load_ms": reference_ms,
                                  "source_bytes": sum(len(text.encode()) for text in tasks.sources(item["language"], item["task"]).values()),
                                  "reference_bytes": sum(len(ref["text"].encode()) for ref in payload["references"]),
                                  "prompt_bytes": len(payload["prompt"].encode()), "request_bytes": len(json.dumps(payload).encode()),
                                  "adapter_wall_ms": None, "acceptance_wall_ms": None, "local_tool_calls": 0}}
            adapter_started = time.monotonic()
            try:
                response = adapter.execute(payload, STATE, PRIOR, key)
                raw["accounting"]["adapter_wall_ms"] = round((time.monotonic() - adapter_started) * 1000)
                raw["response"] = response
                initialized.add(session)
                source = STATE / response["raw"]["response_path"]
                target = output / "provider" / (item["id"] + ".json")
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(source, target)
                raw["provider_artifact"] = {"path": str(target.relative_to(output)), "sha256": hashed(target)}
                checked_started = time.monotonic()
                accepted = execution.check(item["language"], item["task"], workspace,
                                           output / "checks" / item["id"], compiler, item["seed"])
                raw["accounting"]["acceptance_wall_ms"] = round((time.monotonic() - checked_started) * 1000)
                raw["accounting"]["local_tool_calls"] = sum((p["build"] is not None) + (p["run"] is not None) for p in accepted["profiles"])
                raw["acceptance"] = accepted
                raw["status"] = "passed" if accepted["passed"] else "acceptance_failed"
            except Exception as error:
                raw["accounting"]["adapter_wall_ms"] = raw["accounting"]["adapter_wall_ms"] or round((time.monotonic() - adapter_started) * 1000)
                raw["error"] = str(error) if isinstance(error, adapter.AdapterError) else type(error).__name__
                stop = raw["error"]
            raw["candidate_hashes"] = {name: hashed(workspace / name) for name in tasks.sources(item["language"], item["task"])}
            path = output / "raw" / (item["id"] + ".json")
            store(path, raw, key)
            completed.append({"item": item, "status": raw["status"], "raw_path": str(path.relative_to(output)), "sha256": hashed(path)})
            print(json.dumps({"done": len(completed), "planned": len(items), "language": item["language"],
                              "task": item["task"], "context": item["context"], "status": raw["status"]}), flush=True)
            if stop:
                break
    summary = {"version": 1, "evidence_kind": "live_xai" if execute else "unrun_dry", "complete": len(completed) == len(items),
               "planned": len(items), "completed": len(completed), "unexecuted": len(items)-len(completed),
               "stop_reason": redact(stop, key), "attempts": completed, "groups": {}}
    if execute:
        store(output / "budget-after.json", json.loads((STATE / "budget.json").read_text()), key)
    for language in tasks.LANGUAGES:
        records = [json.loads((output / item["raw_path"]).read_text()) for item in completed if item["item"]["language"] == language]
        costs = [record["response"]["usage"]["provider_cost_in_usd_ticks"] for record in records if record["response"]]
        times = [record["accounting"]["adapter_wall_ms"] for record in records if record["response"]]
        summary["groups"][language] = {"attempts": len(records), "passed": sum(r["status"] == "passed" for r in records),
                                      "acceptance_failed": sum(r["status"] == "acceptance_failed" for r in records),
                                      "provider_cost_in_usd_ticks": sum(costs), "median_adapter_wall_ms": statistics.median(times) if times else None,
                                      "completed_cases": sum(r["acceptance"]["completed_cases"] for r in records if r["acceptance"])}
    store(output / "summary.json", summary, key)
    print(json.dumps({"complete": summary["complete"], "completed": len(completed), "planned": len(items), "groups": summary["groups"]}), flush=True)
    return 0 if not execute or summary["complete"] else 1


def validate(report):
    output = report.resolve().parent
    data = json.loads(report.read_text())
    setup = json.loads((output / "setup.json").read_text())
    expected = plan()
    adapter.require(data.get("version") == 1 and data.get("evidence_kind") == "live_xai" and data.get("complete") is True and
                    data.get("planned") == data.get("completed") == len(expected) and data.get("unexecuted") == 0 and
                    data.get("stop_reason") is None and setup.get("execute_approved") is True, "absent, fake or incomplete comparison")
    adapter.require(setup.get("model_settings", {}).get("model") == adapter.MODEL and
                    setup["model_settings"].get("budget_micro_usd") == adapter.LIMIT, "unapproved model/budget")
    adapter.require(set(setup.get("tools", {})) == {"gcc", "g++", "bubblewrap", "python"} and
                    all(tool.get("exit_status") == 0 and tool.get("stdout") for tool in setup["tools"].values()), "missing tool evidence")
    adapter.require(setup.get("isolation_probe", {}).get("exit_status") == 0 and bool(setup.get("compiler_sha256")), "missing isolation/compiler evidence")
    adapter.require(set(setup.get("input_snapshots", {})) ==
                    {"inputs/" + name for name in (*FILES, "public-reference.md")}, "missing source snapshot")
    for name, digest in setup["input_snapshots"].items():
        path = (output / name).resolve()
        adapter.require(path.is_relative_to(output) and path.is_file() and hashed(path) == digest, "input artifact missing/changed")
    adapter.require(len(data.get("attempts", [])) == len(expected), "missing comparison attempt")
    ids, response_ids = set(), set()
    count, ticks = 0, 0
    records = []
    histories = {}
    for item, planned in zip(data["attempts"], expected):
        adapter.require(item.get("item") == planned and planned["id"] not in ids, "duplicate/changed attempt order")
        ids.add(planned["id"])
        path = (output / item["raw_path"]).resolve()
        adapter.require(path.is_relative_to(output) and path.is_file() and hashed(path) == item["sha256"], "raw record missing/changed")
        raw = json.loads(path.read_text())
        records.append(raw)
        adapter.require(raw.get("evidence_kind") == "live_xai" and raw.get("item") == planned and raw.get("status") in ("passed", "acceptance_failed"), "fake or failed infrastructure outcome")
        response = raw["response"]
        adapter.require(response.get("status") == "completed" and response["raw"].get("provider") == "xAI Responses API" and
                        response["raw"].get("model") == adapter.MODEL, "missing real provider response")
        ident = response["raw"]["response_id"]
        adapter.require(ident and ident not in response_ids, "missing/duplicate provider response")
        response_ids.add(ident)
        artifact = raw["provider_artifact"]
        provider_path = (output / artifact["path"]).resolve()
        adapter.require(provider_path.is_relative_to(output) and provider_path.is_file() and
                        hashed(provider_path) == artifact["sha256"] == response["raw"]["response_sha256"], "provider artifact missing/changed")
        provider = json.loads(provider_path.read_text())["response"]
        adapter.require(provider.get("id") == ident and provider.get("model") == adapter.MODEL and
                        provider.get("status") == "completed", "provider identity/status differs")
        usage = response["usage"]
        cost = adapter.integer(usage.get("provider_cost_in_usd_ticks"), "missing real cost accounting")
        adapter.require(provider["usage"].get("cost_in_usd_ticks") == cost and usage.get("tool_calls") == 0,
                        "charge/tool accounting differs")
        ticks += cost
        for field in ("prompt_tokens", "completion_tokens", "reasoning_tokens"):
            adapter.integer(usage.get(field), "missing token accounting")
        provider_usage = provider["usage"]
        adapter.require(usage["prompt_tokens"] == provider_usage.get("input_tokens") and
                        usage["reasoning_tokens"] == provider_usage.get("output_tokens_details", {}).get("reasoning_tokens") and
                        usage["completion_tokens"] + usage["reasoning_tokens"] == provider_usage.get("output_tokens") and
                        provider_usage.get("total_tokens") == provider_usage.get("input_tokens") + provider_usage.get("output_tokens") and
                        usage.get("charged_micro_usd") == (cost + 9999)//10000, "token/charge accounting differs")
        session = (planned["language"], planned["repeat"])
        history_count = histories.get(session, 0) if planned["context"] == "reused" else 0
        adapter.require(response["raw"].get("context_mode") == planned["context"] and
                        response["raw"].get("history_messages") == history_count * 2, "context reuse accounting differs")
        if planned["context"] == "reused":
            histories[session] = history_count + 1
        for field in ("setup_ms", "reference_load_ms", "source_bytes", "reference_bytes", "prompt_bytes", "request_bytes", "adapter_wall_ms", "acceptance_wall_ms", "local_tool_calls"):
            adapter.integer(raw["accounting"].get(field), "missing time/context/tool accounting")
        acceptance = raw["acceptance"]
        profiles = acceptance.get("profiles", [])
        adapter.require(1 <= len(profiles) <= 2 and
                        [profile.get("profile") for profile in profiles] == ["debug", "release"][:len(profiles)],
                        "missing/duplicate profile")
        adapter.require(raw["accounting"]["local_tool_calls"] ==
                        sum((profile.get("build") is not None) + (profile.get("run") is not None) for profile in profiles),
                        "local tool accounting differs")
        adapter.require(acceptance.get("language") == planned["language"] and acceptance.get("task") == planned["task"] and
                        acceptance.get("seed") == planned["seed"] and acceptance.get("planned_cases_per_profile") == tasks.count_cases(planned["task"], planned["seed"]), "acceptance coverage differs")
        project = output / "checks" / planned["id"] / "project"
        driver = project / ("src/main.l001" if planned["language"] == "l001" else
                            "driver.py" if planned["language"] == "python" else "driver.cpp")
        adapter.require(driver.is_file() and hashed(driver) == acceptance.get("driver_sha256"), "hidden driver artifact missing/changed")
        if raw["status"] == "passed":
            adapter.require(acceptance.get("passed") is True and len(acceptance["profiles"]) == 2 and
                            acceptance.get("completed_cases") == tasks.count_cases(planned["task"], planned["seed"])*2, "omitted counted profile")
            for profile in acceptance["profiles"]:
                ran = profile["run"]
                adapter.require(ran["exit_status"] == 0 and not ran["timed_out"] and not ran["output_truncated"] and
                                ran["stdout"] == str(tasks.count_cases(planned["task"], planned["seed"])) + "\n" and
                                not ran["stderr"] and "--unshare-all" in ran["argv"], "failed/unisolated/zero-case acceptance")
                binary = driver if planned["language"] == "python" else project / ("accepted-" + profile["profile"])
                adapter.require(binary.is_file() and hashed(binary) == profile.get("artifact_sha256"), "program artifact missing/changed")
                if planned["language"] != "python":
                    built = profile["build"]
                    adapter.require(built is not None and built.get("exit_status") == 0 and not built.get("timed_out") and
                                    not built.get("output_truncated") and "--unshare-all" in built["argv"], "compiler-only or failed build evidence")
            count += acceptance["completed_cases"]
        else:
            adapter.require(acceptance.get("passed") is False and acceptance.get("profiles"), "missing negative acceptance outcome")
        adapter.require(set(raw["candidate_hashes"]) == set(tasks.sources(planned["language"], planned["task"])), "omitted candidate hash")
        for name, digest in raw["candidate_hashes"].items():
            candidate = output / "workspaces" / planned["id"] / name
            adapter.require(candidate.is_file() and not candidate.is_symlink() and hashed(candidate) == digest, "candidate artifact missing/changed")
    adapter.require(count > 0, "zero positive generated-program coverage")
    for language in tasks.LANGUAGES:
        group = [record for record in records if record["item"]["language"] == language]
        expected_group = {"attempts": len(group), "passed": sum(r["status"] == "passed" for r in group),
                          "acceptance_failed": sum(r["status"] == "acceptance_failed" for r in group),
                          "provider_cost_in_usd_ticks": sum(r["response"]["usage"]["provider_cost_in_usd_ticks"] for r in group),
                          "median_adapter_wall_ms": statistics.median(r["accounting"]["adapter_wall_ms"] for r in group),
                          "completed_cases": sum(r["acceptance"]["completed_cases"] for r in group)}
        adapter.require(data.get("groups", {}).get(language) == expected_group, "summary totals differ from raw evidence")
    before = setup["budget_before"]
    after = json.loads((output / "budget-after.json").read_text())
    adapter.require(before.get("limit_micro_usd") == after.get("limit_micro_usd") == adapter.LIMIT and
                    before.get("gemini_hold") == after.get("gemini_hold") and
                    after.get("blocked") is False and
                    after["calls"][:len(before["calls"])] == before["calls"], "budget policy/previous reservations changed")
    added = after["calls"][len(before["calls"]):]
    adapter.require(len(added) == len(records), "missing provider ledger accounting")
    for call, raw in zip(added, records):
        item, usage = raw["item"], raw["response"]["usage"]
        adapter.require(call.get("state") == "accounted" and call.get("task") == item["task"] and
                        call.get("language") == item["language"] and call.get("context") == item["context"] and
                        call.get("repeat") == item["repeat"] and
                        call.get("run_namespace") == setup["model_settings"].get("run_namespace") and
                        call.get("cost_in_usd_ticks") == usage["provider_cost_in_usd_ticks"] and
                        call.get("charged_micro_usd") == usage["charged_micro_usd"], "provider ledger differs from raw charges")
    adapter.require(after["spent_micro_usd"] - before["spent_micro_usd"] == sum(c["charged_micro_usd"] for c in added) and
                    after["provider_cost_in_usd_ticks"] - before["provider_cost_in_usd_ticks"] == ticks and
                    after["spent_micro_usd"] + adapter.held_pending(after) + after["gemini_hold"]["total_held_micro_usd"] <= adapter.LIMIT,
                    "inconsistent spending or exceeded combined cap")
    for path in output.rglob("*.json"):
        text = path.read_text()
        adapter.require(not adapter.common.XAI_KEY.search(text) and not adapter.common.GOOGLE_KEY.search(text), "unredacted credential pattern")
    return {"version": 1, "status": "passed", "attempts": len(expected), "completed_program_cases": count,
            "provider_cost_in_usd_ticks": ticks, "summary_sha256": hashed(report), "verifier_sha256": hashed(Path(__file__)),
            "limits": "two fixed fixture/order seeds; text-only context reuse; no sampling-seed guarantee, interactive repairs or universal AI advantage claim"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    runner = sub.add_parser("run")
    runner.add_argument("--output", type=Path, required=True)
    runner.add_argument("--compiler", type=Path)
    runner.add_argument("--execute", action="store_true")
    runner.add_argument("--approve-sharing", action="store_true")
    runner.add_argument("--resume-after-timeout", action="store_true")
    verifier = sub.add_parser("verify")
    verifier.add_argument("--report", type=Path, required=True)
    verifier.add_argument("--evidence-output", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "verify":
            result = validate(args.report)
            if args.evidence_output:
                adapter.require(not args.evidence_output.exists() and not args.evidence_output.is_symlink(),
                                "verification artifact already exists")
                store(args.evidence_output, result)
            print(json.dumps(result))
            print("EVIDENCE_GATE=l001-agent-evaluation:passed")
            return 0
        return run(args.output, args.compiler, args.execute, args.approve_sharing, resume=args.resume_after_timeout)
    except Exception as error:
        print(json.dumps({"status": "failed", "error": str(error) if isinstance(error, adapter.AdapterError) else type(error).__name__}))
        if args.command == "verify":
            print("EVIDENCE_GATE=l001-agent-evaluation:failed")
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
