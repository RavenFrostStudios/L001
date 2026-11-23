#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Compare retained execution inputs with current requirements; run no gates.

An unchanged input set is not a passed gate. This ledger does not replace the
specialized validators, current tool/environment checks or committed CI evidence.
"""

import argparse
import json
from pathlib import Path
import re
import sys

import evidence
import local_suite
import reconcile


ROOT = Path(__file__).resolve().parents[2]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def hashes(value):
    require(isinstance(value, dict) and value, "missing execution input hashes")
    for name, digest in value.items():
        require(isinstance(name, str) and name, "invalid execution input path")
        path = Path(name)
        require(name == path.as_posix() and
                not path.is_absolute() and ".." not in path.parts and
                isinstance(digest, str) and re.fullmatch(r"[0-9a-f]{64}", digest),
                "invalid execution input identity")
    return value


def changes(before, after):
    hashes(before)
    hashes(after)
    return [{"path": name, "kind": "added" if name not in before else
             "removed" if name not in after else "modified",
             "beforeSha256": before.get(name), "afterSha256": after.get(name)}
            for name in sorted(set(before) | set(after)) if before.get(name) != after.get(name)]


def selected_impact(gate, root, snapshot, record):
    """Bind the retained selection to execution-time hashes, not a copied tree."""
    require(gate in reconcile.LOCAL_GATES, "unknown selected gate")
    require(record.get("gateId") == gate and record.get("status") == "passed",
            "retained record is not a passed record for this gate")
    workspace = Path(record["environment"]["workspace"]).resolve()
    require(snapshot == (workspace / "source" if gate == "l001-clang-lld" else workspace),
            "snapshot does not identify the gate workspace")
    before = reconcile.required_gate_inputs(snapshot, gate)
    after = reconcile.required_gate_inputs(root, gate)
    reconcile.validate_input_snapshot(record, snapshot, before)
    delta = changes(before, after)
    # Other gates record exact plan/tool/command data as well as source hashes.
    # This is a configuration impact check, not execution or tool revalidation.
    plan_changed = False
    if gate in reconcile.SELECTED_INPUTS:
        name = "tests/external/" + reconcile.PLAN_NAMES[gate]
        plan = reconcile.read(root / name)
        plan_changed = (before.get(name) != after.get(name) or
                        record.get("plannedCommands") != [item["argv"] for item in plan["commands"]] or
                        record.get("plannedArtifacts") != plan["artifacts"] + [evidence.INPUT_SNAPSHOT_ARTIFACT] or
                        [(item.get("name"), item.get("argv")) for item in record.get("toolVersions", [])] !=
                        [(item["name"], item["argv"]) for item in plan["tools"]])
    return {"assessment": "refresh_required" if delta or plan_changed else "inputs_unchanged_not_gate_pass",
            "requiredInputHashes": after, "retainedSelectedHashes": before,
            "changes": delta, "requiredPlanChanged": plan_changed,
            "gatePassEstablished": False}


def aggregate_impact(root, path):
    receipt = reconcile.read(path)
    require(receipt.get("kind") == "l001-full-gcc-suite" and receipt.get("version") == 1 and
            receipt.get("status") == "passed" and receipt.get("exit_status") == 0 and
            receipt.get("timed_out") is False and receipt.get("argv") == local_suite.COMMAND and
            receipt.get("root") == receipt.get("cwd") == str(root), "invalid retained full GCC receipt")
    before = hashes(receipt.get("inputs_before"))
    require(before == receipt.get("inputs_after"), "retained aggregate inputs changed during execution")
    stdout = local_suite.read_artifact(receipt.get("stdout"), path.parent)
    local_suite.read_artifact(receipt.get("stderr"), path.parent)
    require(receipt.get("coverage") == local_suite.parse_aggregate(stdout, receipt.get("registry", [])),
            "retained aggregate omitted or changed raw coverage")
    delta = changes(before, local_suite.snapshot_inputs(root))
    return {"assessment": "refresh_required" if delta else "inputs_unchanged_not_gate_pass",
            "receiptPath": str(path.relative_to(root)), "receiptSha256": reconcile.digest(path),
            "changes": delta, "gatePassEstablished": False,
            "note": "Use local_suite.validate_receipt for current source/tool/environment and raw-log acceptance."}


def assess(root, index_path):
    root, index_path = Path(root).resolve(), Path(index_path).resolve()
    index_hash = reconcile.digest(index_path)
    index = reconcile.read(index_path)
    require(index.get("version") == 1 and index.get("sourceRoot") == str(root), "wrong index source root")
    require(index.get("windowsOwnerRequired") is True, "owner-required Windows scope must be preserved")
    definitions = reconcile.read(root / "tests/external/gates-v1.json")["gates"]
    expected = {item["id"]: item["verifierCommand"] for item in definitions if item["id"] != reconcile.GATE}
    items = index.get("gates")
    require(isinstance(items, list) and len(items) == len(expected) and
            {item["id"] for item in items} == set(expected), "missing, duplicate or unknown gate")
    current_before = local_suite.snapshot_inputs(root)
    results = []
    for item in items:
        gate = item["id"]
        require(item.get("verifierCommand") == expected[gate], "verifier command changed")
        path = reconcile.checked_file(root, item.get("recordPath"), item.get("recordSha256"))
        record = reconcile.read(path)
        # Validate retained evidence in place only. Never invoke its commands.
        evidence.validate_record(record, gate, "passed")
        require(record.get("status") == "passed", "unrun/failed evidence cannot support an input assessment")
        if gate in reconcile.LOCAL_GATES:
            require(item.get("scope") in ("current_snapshot", "blocked"), "local gate scope is invalid")
            snapshot = reconcile.resolve(root, item.get("snapshotPath"))
            result = selected_impact(gate, root, snapshot, record)
        else:
            require(gate in reconcile.HISTORICAL_GATES, "unknown historical gate")
            result = {"assessment": "revision_verification_required" if gate != "l001-agent-evaluation"
                      else "frozen_provider_study_only", "gatePassEstablished": False,
                      "note": "Retained evidence stays historical; current revision/target approval and specialized validation required."
                      if gate != "l001-agent-evaluation" else
                      "No paid rerun requested; retained frozen-provider study is not current compiler/model support."}
        results.append({"id": gate, "verifierCommand": item["verifierCommand"],
                        "recordPath": item["recordPath"], "recordSha256": reconcile.digest(path), **result})
    aggregate = aggregate_impact(root, reconcile.resolve(root, index.get("localSuiteReceipt")))
    require(reconcile.digest(index_path) == index_hash, "evidence index changed while assessing impact")
    for item in items:
        reconcile.checked_file(root, item["recordPath"], item["recordSha256"])
    require(current_before == local_suite.snapshot_inputs(root), "inputs changed while assessing impact")
    return {"version": 1, "kind": "l001-input-impact-ledger", "sourceRoot": str(root),
            "indexPath": str(index_path.relative_to(root)), "indexSha256": index_hash,
            "policyHashes": {name: reconcile.digest(root / name) for name in
                             ("tests/external/input_impact.py", "tests/external/reconcile.py",
                              "tests/external/local_suite.py")},
            "currentInputHashes": current_before, "aggregate": aggregate, "gates": results,
            "reconciliation": {"id": reconcile.GATE, "assessment": "requires_current_evidence_closeout",
                               "gatePassEstablished": False},
            "externalGatesExecuted": False, "anyGatePassEstablished": False,
            "scope": "Input-impact assessment only; not numerical, platform, benchmark or baseline acceptance."}


def validate(value, root, index_path):
    require(value == assess(root, index_path), "ledger is stale, partial or modified")
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--index", type=Path, default=reconcile.DEFAULT_INDEX)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--output", type=Path)
    action.add_argument("--validate", type=Path)
    args = parser.parse_args()
    try:
        result = assess(args.root, args.index) if args.output else validate(
            reconcile.read(args.validate), args.root, args.index)
        if args.output:
            output, root = args.output.resolve(), args.root.resolve()
            require(output.is_relative_to(root / "build") or output.is_relative_to(root / "docs/evidence"),
                    "ledger output must be below build/ or docs/evidence/")
            with args.output.open("x", encoding="utf-8") as stream:
                stream.write(json.dumps(result, indent=2, sort_keys=True) + "\n")
        print("L001_INPUT_IMPACT=assessed")
        print("L001_INPUT_IMPACT_GATE_PASSES=0")
        for gate in result["gates"]:
            print(f"{gate['id']}={gate['assessment']}")
        return 0
    except (ValueError, OSError, KeyError, TypeError) as exc:
        print(f"L001_INPUT_IMPACT=failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
