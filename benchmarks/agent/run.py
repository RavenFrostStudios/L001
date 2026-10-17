#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""External, opt-in agent adapter benchmark runner."""

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import re
import shutil
import signal
import subprocess
import sys
import time


ROOT = Path(__file__).resolve().parents[2]
FAMILIES = {
    "scalar_algorithms_checked_numeric_edges",
    "array_filtering_aggregation_loops",
    "sorting_binary_search_duplicates_empty",
    "file_reading_malformed_missing_input",
    "multimodule_error_or_parameter_type_refactor",
    "ownership_bounds_copy_bug_repair",
    "deterministic_packed_record_array_simulation",
}
SECRET_KEYS = {"api_key", "apikey", "authorization", "password", "secret",
               "access_token", "refresh_token", "client_secret", "credential",
               "private_key"}
SECRET_TEXT = re.compile(r"(?i)(?:AIza[A-Za-z0-9_-]{20,}|AQ\.[A-Za-z0-9_.-]{20,}|xai-[A-Za-z0-9_.-]{20,}|sk-[A-Za-z0-9_-]{8,}|Bearer\s+[A-Za-z0-9._~+/-]+|(?:api[_-]?key|password|secret|token)\s*[:=]\s*[^\s,}\"]+)")
OUTPUT_LIMIT = 65536


def reject_nonfinite(value):
    raise ValueError(f"non-finite JSON number: {value}")


def redact(value, credential=None):
    if isinstance(value, dict):
        return {key: "[REDACTED]" if key.lower() in SECRET_KEYS else redact(item, credential)
                for key, item in value.items()}
    if isinstance(value, list):
        return [redact(item, credential) for item in value]
    if isinstance(value, str):
        result = value.replace(credential, "[REDACTED]") if credential else value
        return SECRET_TEXT.sub("[REDACTED]", result)
    return value


def write_json(path, value, credential=None):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(redact(value, credential), indent=2, sort_keys=True) + "\n")


def relative_file(name):
    if not isinstance(name, str):
        raise ValueError("task path must be a string")
    path = Path(name)
    if path.is_absolute() or ".." in path.parts:
        raise ValueError(f"path must stay under project root: {name}")
    resolved = (ROOT / path).resolve()
    if not resolved.is_relative_to(ROOT) or not resolved.exists():
        raise ValueError(f"missing or external task path: {name}")
    return resolved


def load_tasks(path):
    data = json.loads(path.read_text())
    if data.get("version") != 1 or data.get("target_language") != "L001":
        raise ValueError("unsupported task manifest")
    tasks = data.get("tasks")
    if (not isinstance(tasks, list) or len(tasks) != len(FAMILIES) or
            any(not isinstance(t, dict) for t in tasks) or
            {t.get("family") for t in tasks} != FAMILIES):
        raise ValueError("task manifest must cover every Section 25 family")
    ids = [t.get("id") for t in tasks]
    if len(ids) != len(set(ids)) or any(not isinstance(i, str) or not re.fullmatch(r"[a-z0-9_]+", i) for i in ids):
        raise ValueError("task IDs must be unique safe identifiers")
    for task in tasks:
        if not isinstance(task.get("prompt"), str) or not task["prompt"]:
            raise ValueError(f"missing task prompt: {task['id']}")
        if not isinstance(task.get("reference"), list):
            raise ValueError(f"missing reference list: {task['id']}")
        starter = relative_file(task["starter"])
        if not starter.is_dir() or any(p.is_symlink() for p in starter.rglob("*")):
            raise ValueError(f"starter is not a directory: {task['id']}")
        if not relative_file(task["acceptance"]).is_file():
            raise ValueError(f"acceptance is not a file: {task['id']}")
        for name in task["reference"]:
            if not relative_file(name).is_file():
                raise ValueError(f"reference is not a file: {name}")
    return data


def invoke(command, payload, cwd, timeout_ms):
    started = time.monotonic()
    try:
        process = subprocess.Popen(command, cwd=cwd, stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   start_new_session=True)
        try:
            stdout, stderr = process.communicate(payload, timeout=timeout_ms / 1000)
            timeout = False
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            stdout, stderr = process.communicate()
            timeout = True
        return {"exit_code": process.returncode, "timed_out": timeout,
                "wall_ms": round((time.monotonic() - started) * 1000),
                "stdout": stdout[:OUTPUT_LIMIT].decode("utf-8", "replace"),
                "stderr": stderr[:OUTPUT_LIMIT].decode("utf-8", "replace"),
                "output_truncated": len(stdout) > OUTPUT_LIMIT or len(stderr) > OUTPUT_LIMIT}
    except OSError as error:
        return {"exit_code": None, "timed_out": False,
                "wall_ms": round((time.monotonic() - started) * 1000),
                "stdout": "", "stderr": str(error), "output_truncated": False}


def stage(task, workspace):
    started = time.monotonic()
    starter = relative_file(task["starter"])
    shutil.copytree(starter, workspace, symlinks=False)
    files = [p for p in workspace.rglob("*") if p.is_file()]
    return round((time.monotonic() - started) * 1000), sum(p.stat().st_size for p in files)


def reported_usage(attempts, key):
    values = []
    for item in attempts:
        usage = item["accounting"]["usage"]
        if (isinstance(usage, dict) and isinstance(usage.get(key), (int, float)) and
                not isinstance(usage[key], bool) and math.isfinite(usage[key]) and
                usage[key] >= 0):
            values.append(usage[key])
    return {"total": sum(values) if values else None, "reported_attempts": len(values)}


def attempt(task, seed, repeat, context, session_key, reference_names, args, run_id, credential):
    workspace = args.output / "workspaces" / run_id
    setup_ms, setup_bytes = stage(task, workspace)
    reference_started = time.monotonic()
    references = [{"path": name, "text": relative_file(name).read_text()}
                  for name in reference_names]
    reference_load_ms = round((time.monotonic() - reference_started) * 1000)
    prompt_bytes = len(task["prompt"].encode())
    reference_bytes = sum(len(ref["text"].encode()) for ref in references)
    request = {"protocol_version": 1, "task_id": task["id"], "family": task["family"],
               "prompt": task["prompt"], "workspace": str(workspace), "seed": seed,
               "repeat": repeat, "context_mode": context, "session_key": session_key,
               "references": references, "model_settings": args.model_settings}
    payload = json.dumps(request).encode()
    accounting = {"setup_time_ms": setup_ms, "setup_bytes": setup_bytes,
                  "reference_load_ms": reference_load_ms,
                  "reference_bytes": reference_bytes,
                  "reference_tokens_estimate": math.ceil(reference_bytes / 4),
                  "prompt_bytes": prompt_bytes,
                  "prompt_tokens_estimate": math.ceil(prompt_bytes / 4),
                  "request_bytes": len(payload),
                  "adapter_wall_ms": None, "acceptance_wall_ms": None,
                  "usage": None}
    command = [str(args.adapter_command), *args.adapter_arg]
    called = invoke(command, payload, workspace, args.timeout_ms)
    accounting["adapter_wall_ms"] = called["wall_ms"]
    response = None
    if not called["timed_out"] and not called["output_truncated"]:
        try:
            response = json.loads(called["stdout"], parse_constant=reject_nonfinite)
            if not isinstance(response, dict) or response.get("protocol_version") != 1:
                raise ValueError("invalid adapter protocol")
            usage = response.get("usage")
            if isinstance(usage, dict):
                accounting["usage"] = usage
        except (json.JSONDecodeError, ValueError):
            response = None
    if response is not None:
        called["stdout"] = json.dumps(redact(response, credential), separators=(",", ":"))
    status = "timeout" if called["timed_out"] else "adapter_failed"
    acceptance = None
    if response is not None and response.get("status") == "completed" and called["exit_code"] == 0:
        checked = invoke([sys.executable, str(ROOT / "benchmarks/agent/check.py"),
                          "--task", task["id"], "--workspace", str(workspace),
                          "--acceptance", str(relative_file(task["acceptance"])),
                          "--compiler", str(args.compiler)], b"", ROOT, 90000)
        accounting["acceptance_wall_ms"] = checked["wall_ms"]
        try:
            acceptance = json.loads(checked["stdout"])
        except json.JSONDecodeError:
            acceptance = {"passed": False, "checker_error": checked}
        status = "passed" if checked["exit_code"] == 0 and acceptance.get("passed") is True else "acceptance_failed"
    raw = {"schema_version": 1, "run_id": run_id, "request": request,
           "adapter_process": called, "adapter_response": response,
           "acceptance": acceptance, "status": status, "accounting": accounting}
    raw_path = args.output / "raw" / f"{run_id}.json"
    write_json(raw_path, raw, credential)
    return {"run_id": run_id, "task_id": task["id"], "seed": seed,
            "repeat": repeat, "context_mode": context, "status": status,
            "accounting": accounting, "raw_path": str(raw_path.relative_to(args.output))}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", type=Path, default=ROOT / "benchmarks/agent/tasks.json")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--tasks", default="all", help="comma-separated task IDs or all")
    parser.add_argument("--repeats", type=int, default=1)
    parser.add_argument("--seeds", default="1", help="comma-separated integer seeds")
    parser.add_argument("--contexts", default="cold,reused")
    parser.add_argument("--timeout-ms", type=int, default=120000)
    parser.add_argument("--compiler", type=Path)
    parser.add_argument("--adapter-command", type=Path)
    parser.add_argument("--adapter-arg", action="append", default=[])
    parser.add_argument("--credential-env", help="environment variable containing operator credential")
    parser.add_argument("--model-settings-file", type=Path,
                        help="JSON object of model/version/parameter settings (no credentials)")
    parser.add_argument("--execute", action="store_true", help="opt in to adapter calls")
    parser.add_argument("--local-adapter", action="store_true", help="only for local mock adapters")
    parser.add_argument("--stop-on-adapter-failure", action="store_true",
                        help="stop scheduling after an adapter failure or timeout")
    args = parser.parse_args()
    try:
        manifest = load_tasks(args.manifest)
        args.model_settings = json.loads(args.model_settings_file.read_text(),
                                         parse_constant=reject_nonfinite) if args.model_settings_file else {}
        if not isinstance(args.model_settings, dict):
            raise ValueError("model settings must be a JSON object")
        selected = args.tasks.split(",") if args.tasks != "all" else [t["id"] for t in manifest["tasks"]]
        by_id = {t["id"]: t for t in manifest["tasks"]}
        if not selected or len(selected) != len(set(selected)) or any(i not in by_id for i in selected):
            raise ValueError("unknown or duplicate task ID")
        seeds = [int(part) for part in args.seeds.split(",")]
        contexts = args.contexts.split(",")
        if (not seeds or len(seeds) != len(set(seeds)) or not contexts or
                len(contexts) != len(set(contexts)) or any(c not in ("cold", "reused") for c in contexts) or
                args.repeats < 1 or args.repeats > 100 or args.timeout_ms < 1 or args.timeout_ms > 3600000):
            raise ValueError("invalid seeds, contexts, repeats, or timeout")
        planned_attempts = len(selected) * len(seeds) * len(contexts) * args.repeats
        if planned_attempts > 1000:
            raise ValueError("attempt count exceeds 1000-run safety limit")
        if args.output.exists():
            raise ValueError("output directory already exists")
        args.output = args.output.resolve()
        if args.compiler:
            args.compiler = args.compiler.resolve()
        if args.local_adapter and (not args.adapter_command or not args.execute):
            raise ValueError("local adapter requires --execute and --adapter-command")
        credential = os.environ.get(args.credential_env, "") if args.credential_env else ""
        if not args.execute:
            provider_work = "unrun_no_execute"
        elif not args.adapter_command:
            provider_work = "unrun_no_adapter"
        elif args.local_adapter:
            provider_work = "unrun_mock_only"
        elif not args.credential_env:
            provider_work = "unrun_credentials_not_configured"
        elif not credential:
            provider_work = "unrun_missing_credentials"
        else:
            provider_work = "external_adapter_executed"
        if provider_work in ("external_adapter_executed", "unrun_mock_only") and not args.compiler:
            raise ValueError("--compiler required for executed adapter runs")
        args.output.mkdir(parents=True)
        attempts = []
        stop_reason = None
        if provider_work in ("external_adapter_executed", "unrun_mock_only"):
            sent_references = set()
            for repeat in range(1, args.repeats + 1):
                if stop_reason:
                    break
                for seed in seeds:
                    if stop_reason:
                        break
                    for context in contexts:
                        if stop_reason:
                            break
                        session = f"r{repeat}-s{seed}-{context}"
                        for task_id in selected:
                            task = by_id[task_id]
                            run_id = f"{session}-{task_id}"
                            reference_names = [name for name in task["reference"]
                                               if context == "cold" or (session, name) not in sent_references]
                            sent_references.update((session, name) for name in task["reference"])
                            attempts.append(attempt(task, seed, repeat, context, session if context == "reused" else run_id,
                                                    reference_names, args, run_id, credential))
                            if args.stop_on_adapter_failure and attempts[-1]["status"] in ("adapter_failed", "timeout"):
                                stop_reason = attempts[-1]["status"]
                                break
        counts = {status: sum(item["status"] == status for item in attempts)
                  for status in ("passed", "acceptance_failed", "adapter_failed", "timeout")}
        aggregate = {key: sum(item["accounting"][key] or 0 for item in attempts)
                     for key in ("setup_time_ms", "setup_bytes", "reference_load_ms",
                                 "reference_bytes", "reference_tokens_estimate",
                                 "prompt_bytes", "prompt_tokens_estimate", "request_bytes",
                                 "adapter_wall_ms", "acceptance_wall_ms")}
        aggregate["adapter_reported_usage"] = {
            key: reported_usage(attempts, key)
            for key in ("prompt_tokens", "completion_tokens", "reasoning_tokens",
                        "tool_calls", "tool_time_ms", "model_time_ms", "human_time_ms")}
        gcc_probe = invoke(["gcc", "--version"], b"", ROOT, 5000)
        native_cc = os.environ.get("L001_TEST_CC", "gcc")
        native_probe = invoke([native_cc, "--version"], b"", ROOT, 5000)
        native_family = "clang" if "clang" in Path(native_cc).name else "gcc"
        environment = {"platform": platform.platform(), "python": platform.python_version(),
                       "gcc_version": gcc_probe["stdout"].splitlines()[0] if gcc_probe["exit_code"] == 0 else None,
                       "compiler_sha256": hashlib.sha256(args.compiler.read_bytes()).hexdigest() if args.compiler and args.compiler.is_file() else None,
                       "manifest_sha256": hashlib.sha256(args.manifest.read_bytes()).hexdigest(),
                       "native_compiler": native_cc,
                       "native_compiler_version": native_probe["stdout"].splitlines()[0] if native_probe["exit_code"] == 0 else None,
                       "native_profiles": [native_family + " debug", native_family + " release"],
                       "adapter_command": [str(args.adapter_command), *args.adapter_arg] if args.adapter_command else None,
                       "model_settings": args.model_settings,
                       "timeout_ms": args.timeout_ms}
        report = {"schema_version": 1, "provider_work": provider_work,
                  "planned_attempts": planned_attempts,
                  "executed_attempts": len(attempts), "counts": counts,
                  "unexecuted_attempts": planned_attempts - len(attempts),
                  "stop_reason": stop_reason,
                  "configuration": {"tasks": selected, "seeds": seeds,
                                    "repeats": args.repeats, "contexts": contexts,
                                    "adapter_timeout_ms": args.timeout_ms},
                  "comparison_targets_pending": manifest["comparison_targets_pending"],
                  "accounting_note": "Token estimates use UTF-8 bytes / 4; actual usage is adapter-reported only.",
                  "aggregate_accounting": aggregate,
                  "environment": environment,
                  "attempts": attempts}
        write_json(args.output / "summary.json", report, credential)
        print(json.dumps({"provider_work": provider_work, "planned_attempts": report["planned_attempts"],
                          "executed_attempts": len(attempts), "counts": counts}, sort_keys=True))
        return 0
    except (ValueError, OSError, KeyError, TypeError, json.JSONDecodeError) as error:
        print(f"agent harness: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
