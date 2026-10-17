#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Prepare or explicitly execute an L001-only Gemini pilot, not the full comparison."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

import gemini_adapter as adapter
import run as harness

ROOT = adapter.ROOT
REFERENCE = "benchmarks/agent/public-reference.md"
STATE = ROOT / "build/gemini-pilot-state"


def prepare(output, compiler, execute, approve_sharing, key_file, tasks):
    output = output.resolve()
    adapter.require(output.is_relative_to(ROOT / "build") and not output.exists(),
                    "use a new output directory inside project build/")
    adapter.require(tasks == "all" or tasks in {t["id"] for t in harness.load_tasks(ROOT / "benchmarks/agent/tasks.json")["tasks"]},
                    "choose one reviewed task ID or all")
    key = None
    if execute:
        adapter.require(approve_sharing, "explicit sharing approval required before execution")
        adapter.require(compiler is not None and compiler.is_file(), "a built local L001 compiler is required")
        key = adapter.credential(key_file)
        # Reject a frozen ledger before scheduling misleading blocked attempts.
        if (STATE / "budget.json").exists():
            with adapter.budget(STATE, {"budget_micro_usd": 5000000}):
                pass
    manifest = harness.load_tasks(ROOT / "benchmarks/agent/tasks.json")
    for task in manifest["tasks"]:
        task["reference"] = [REFERENCE]
    output.mkdir(parents=True)
    manifest_path = output / "pilot-tasks.json"
    settings_path = output / "model-settings.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n")
    settings = {"model": adapter.MODEL, "budget_micro_usd": 5000000,
                "data_sharing_approved": bool(execute and approve_sharing),
                "temperature": 0, "max_output_tokens": 8192,
                "run_namespace": hashlib.sha256(str(output).encode()).hexdigest()}
    settings_path.write_text(json.dumps(settings, indent=2) + "\n")
    hashed = [ROOT / REFERENCE, ROOT / "benchmarks/agent/tasks.json",
              ROOT / "benchmarks/agent/gemini_adapter.py", Path(__file__),
              ROOT / "benchmarks/agent/run.py", ROOT / "benchmarks/agent/check.py"]
    for task in manifest["tasks"]:
        hashed.extend(sorted((ROOT / task["starter"]).rglob("*.l001")))
    approval = {"version": 1, "scope": "L001-only one-shot pilot; Python/C++ and full agent gate remain unrun",
                "owner_budget_usd": 5, "owner_provider": "Google AI Studio",
                "sharing_approved_for_this_run": settings["data_sharing_approved"],
                "shared_budget_state": str(STATE.relative_to(ROOT)),
                "pricing_url": "https://ai.google.dev/gemini-api/docs/pricing.md",
                "model_url": "https://ai.google.dev/gemini-api/docs/models/gemini-3.8-flash",
                "pricing_valid_until": str(adapter.PRICING_UNTIL),
                "cost_method": "conservative published paid-rate quotes; invoice and free entitlement unknown",
                "inputs_sha256": {str(path.relative_to(ROOT)): hashlib.sha256(path.read_bytes()).hexdigest() for path in hashed}}
    (output / "pilot-setup.json").write_text(json.dumps(approval, indent=2) + "\n")
    command = [sys.executable, str(ROOT / "benchmarks/agent/run.py"),
               "--manifest", str(manifest_path), "--output", str(output / "results"),
               "--tasks", tasks, "--contexts", "cold", "--seeds", "1", "--repeats", "1",
               "--model-settings-file", str(settings_path), "--timeout-ms", "120000",
               "--stop-on-adapter-failure"]
    environment = os.environ.copy()
    if execute:
        environment.update(GEMINI_API_KEY=key, L001_GEMINI_STATE=str(STATE))
        command.extend(["--execute", "--credential-env", "GEMINI_API_KEY",
                        "--compiler", str(compiler.resolve()), "--adapter-command", sys.executable,
                        "--adapter-arg", str(ROOT / "benchmarks/agent/gemini_adapter.py")])
    result = subprocess.run(command, cwd=ROOT, env=environment, check=False)
    if result.returncode:
        return result.returncode
    report = json.loads((output / "results/summary.json").read_text())
    if execute:
        # An adapter invocation alone is not provider or acceptance success.
        return 0 if report["executed_attempts"] == report["planned_attempts"] > 0 and report["counts"]["passed"] == report["executed_attempts"] else 1
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--compiler", type=Path)
    parser.add_argument("--tasks", default="scalar_checked_edges", help="one task ID or all")
    parser.add_argument("--credential-file", type=Path, default=ROOT / ".env.gemini")
    parser.add_argument("--execute", action="store_true")
    parser.add_argument("--approve-sharing", action="store_true")
    args = parser.parse_args()
    try:
        return prepare(args.output, args.compiler, args.execute, args.approve_sharing,
                       args.credential_file, args.tasks)
    except (adapter.AdapterError, OSError, ValueError, KeyError, TypeError):
        print("Gemini pilot stopped: check local credential, explicit approval, compiler and new build/ output path. No key was logged.", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
