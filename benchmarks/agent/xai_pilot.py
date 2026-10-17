#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Stage an explicitly approved, scrubbed L001-only xAI pilot."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import xai_adapter as adapter
import run as harness

ROOT = harness.ROOT
REFERENCE = "benchmarks/agent/public-reference.md"
STATE = ROOT / "build/xai-pilot-state"
PRIOR = ROOT / "build/gemini-pilot-state"


def prepare(output, compiler, execute, approve_sharing, key_file, tasks, resume_after_funding=False):
    output = output.resolve()
    adapter.require(output.is_relative_to(ROOT / "build") and not output.exists(),
                    "use a new output directory inside project build/")
    manifest = harness.load_tasks(ROOT / "benchmarks/agent/tasks.json")
    adapter.require(tasks == "all" or tasks in {task["id"] for task in manifest["tasks"]},
                    "choose one reviewed task or all")
    key = None
    hold = None
    adapter.require(not resume_after_funding or execute, "funding retry requires explicit execution")
    if execute:
        adapter.require(approve_sharing, "explicit sharing approval required")
        adapter.require(compiler is not None and compiler.is_file(), "built L001 compiler required")
        key = adapter.credential(key_file)
        if resume_after_funding:
            adapter.resume_after_funding(STATE, PRIOR, key, approve_sharing)
        with adapter.budget(STATE, PRIOR) as (_, ledger):
            hold = ledger["gemini_hold"]
    for task in manifest["tasks"]:
        task["reference"] = [REFERENCE]
    output.mkdir(parents=True)
    manifest_path = output / "pilot-tasks.json"
    settings_path = output / "model-settings.json"
    adapter.store(manifest_path, manifest)
    settings = {"model": adapter.MODEL, "budget_micro_usd": adapter.LIMIT,
                "data_sharing_approved": bool(execute and approve_sharing),
                "max_output_tokens": adapter.MAX_OUTPUT, "reasoning_effort": "low"}
    adapter.store(settings_path, settings)
    hashed = [ROOT / REFERENCE, ROOT / "benchmarks/agent/tasks.json",
              ROOT / "benchmarks/agent/xai_adapter.py", Path(__file__),
              ROOT / "benchmarks/agent/gemini_adapter.py", ROOT / "benchmarks/agent/run.py",
              ROOT / "benchmarks/agent/check.py"]
    for task in manifest["tasks"]:
        hashed.extend(sorted((ROOT / task["starter"]).rglob("*.l001")))
    setup = {"version": 1, "scope": "L001-only cold one-shot pilot; full comparison gate remains unrun",
             "owner_provider": "xAI", "model": adapter.MODEL, "owner_combined_budget_usd": 5,
             "sharing_approved_for_this_run": settings["data_sharing_approved"],
             "shared_content": "reviewed public-reference.md and original task prompt/starter files only",
             "xai_state": str(STATE.relative_to(ROOT)), "gemini_state": str(PRIOR.relative_to(ROOT)),
             "gemini_hold": hold, "pricing_url": "https://docs.x.ai/developers/models/grok-4.7",
             "pricing_review_expires": str(adapter.PRICING_UNTIL),
             "cost_method": "provider-reported cost_in_usd_ticks; ceil-microUSD accounting plus unresolved Gemini hold",
             "reservation": "twice the documented configured output cap; UTF-8 byte input bound plus overhead and safety margin; all previous unresolved holds retained",
             "output_cap_reference": "https://docs.x.ai/developers/model-capabilities/text/comparison",
             "explicit_funding_retry": resume_after_funding,
             "sampling_seed": "unsupported; harness seed is not a provider sampling seed",
             "privacy": "store:false does not establish zero data retention; default audit retention may apply",
             "inputs_sha256": {str(path.relative_to(ROOT)): hashlib.sha256(path.read_bytes()).hexdigest() for path in hashed}}
    adapter.store(output / "pilot-setup.json", setup)
    command = [sys.executable, str(ROOT / "benchmarks/agent/run.py"),
               "--manifest", str(manifest_path), "--output", str(output / "results"),
               "--tasks", tasks, "--contexts", "cold", "--seeds", "1", "--repeats", "1",
               "--model-settings-file", str(settings_path), "--timeout-ms", "120000",
               "--stop-on-adapter-failure"]
    environment = os.environ.copy()
    environment.pop("GEMINI_API_KEY", None)
    if execute:
        environment.update(XAI_API_KEY=key, L001_XAI_STATE=str(STATE), L001_GEMINI_STATE=str(PRIOR))
        command.extend(["--execute", "--credential-env", "XAI_API_KEY",
                        "--compiler", str(compiler.resolve()), "--adapter-command", sys.executable,
                        "--adapter-arg", str(ROOT / "benchmarks/agent/xai_adapter.py")])
    result = subprocess.run(command, cwd=ROOT, env=environment, check=False)
    if result.returncode:
        return result.returncode
    summary = json.loads((output / "results/summary.json").read_text())
    if execute:
        return 0 if summary["executed_attempts"] == summary["planned_attempts"] > 0 and summary["counts"]["passed"] == summary["executed_attempts"] else 1
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--compiler", type=Path)
    parser.add_argument("--tasks", default="scalar_checked_edges", help="one task ID or all")
    parser.add_argument("--credential-file", type=Path, default=ROOT / ".env.xai")
    parser.add_argument("--execute", action="store_true")
    parser.add_argument("--approve-sharing", action="store_true")
    parser.add_argument("--resume-after-funding", action="store_true", help="explicitly resume the initial unfunded HTTP 403 while retaining its hold")
    args = parser.parse_args()
    try:
        return prepare(args.output, args.compiler, args.execute, args.approve_sharing, args.credential_file, args.tasks, args.resume_after_funding)
    except (adapter.AdapterError, OSError, ValueError, KeyError, TypeError):
        print("xAI pilot stopped: check local key, approval, compiler, combined budget and new build/ path. No key was logged.", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
