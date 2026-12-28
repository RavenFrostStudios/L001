#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Reconcile retained evidence with current inputs without rerunning external gates.

A valid audit may honestly be blocked. Only a ready audit emits the Bell passed
marker; --allow-blocked makes an honest incomplete audit inspectable, not passed.
"""

import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

import evidence


ROOT = Path(__file__).resolve().parents[2]
DEFAULT_INDEX = ROOT / "docs/evidence/reconciliation-v1.json"
GATE = "l001-evidence-reconciliation"
LOCAL_GATES = {"l001-cmake-gcc", "l001-clang-lld", "l001-m2-sanitizers",
               "l001-runtime-measurements"}
HISTORICAL_GATES = {"l001-clean-ci", "l001-windows-scope", "l001-agent-evaluation"}
PRODUCTION = ("compiler", "schemas", "CMakeLists.txt", "CMakePresets.json")
CLANG_INPUTS = ("compiler", "tests", "examples", "schemas", "benchmarks", "docs", ".github",
                "CMakeLists.txt", "CMakePresets.json", ".gitignore", "LICENSE-APACHE",
                "LICENSE-MIT", "NOTICE", "README.md",
                "RFS_AI_Language_Codex_Astra_Design_v0_1.md", "experiments/seed-compiler")
SELECTED_INPUTS = {
    "l001-cmake-gcc": (),
    "l001-m2-sanitizers": (
        "tests/external/sanitizer_matrix.py", "tests/m2_matrix.sh",
        "tests/build_compiler.sh", "tests/native_cc.sh", "tests/fixtures/m2_matrix",
        "tests/fixtures/cleanup", "tests/fixtures/text_runtime", "tests/fixtures/array_runtime",
        "tests/fixtures/question_mark"),
    "l001-runtime-measurements": (
        "benchmarks/runtime", "tests/external/runtime_measurements.py",
        "tests/build_compiler.sh", "tests/native_cc.sh"),
}
PLAN_NAMES = {"l001-cmake-gcc": "cmake-gcc.plan.json",
              "l001-m2-sanitizers": "m2-sanitizers.plan.json",
              "l001-runtime-measurements": "runtime-measurements.plan.json"}


class ReconciliationError(ValueError):
    pass


def require(condition, reason):
    if not condition:
        raise ReconciliationError(reason)


def read(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def digest(path):
    return evidence.sha256_file(Path(path))


def resolve(root, value):
    require(isinstance(value, str) and value, "missing evidence path")
    path = (root / value).resolve()
    require(path.is_relative_to(root) and path != root, "evidence path escapes project")
    return path


def checked_file(root, value, expected):
    path = resolve(root, value)
    require(path.is_file() and digest(path) == expected, f"missing or changed evidence: {value}")
    return path


def file_map(root, names):
    result = {}
    for name in names:
        path = root / name
        require(path.exists() and not path.is_symlink(), f"snapshot input missing: {name}")
        paths = sorted(path.rglob("*")) if path.is_dir() else [path]
        for child in paths:
            relative = child.relative_to(root)
            if "__pycache__" in relative.parts or "build" in relative.parts:
                continue
            require(not child.is_symlink(), f"snapshot input is a symlink: {relative}")
            if child.is_file():
                result[str(relative)] = digest(child)
    require(result, "empty snapshot input map")
    return result


def compare_inputs(root, snapshot, names):
    expected = file_map(root, names)
    retained = file_map(snapshot, names)
    require(expected == retained, "current source differs from gate snapshot: " +
            ", ".join(sorted(name for name in set(expected) | set(retained)
                             if expected.get(name) != retained.get(name))[:8]))
    return expected


def clang_inputs(root):
    return {name: value for name, value in file_map(root, CLANG_INPUTS).items()
            if not name.startswith("docs/evidence/")}


def required_gate_inputs(root, gate):
    """The same source selection is used for impact planning and gate validation."""
    require(gate in LOCAL_GATES, "unknown current-snapshot gate: " + gate)
    if gate == "l001-clang-lld":
        return clang_inputs(root)
    return file_map(root, (*PRODUCTION, *SELECTED_INPUTS[gate],
                           "tests/external/" + PLAN_NAMES[gate]))


def validate_input_snapshot(record, snapshot, selected):
    captured = record.get("inputSnapshot", {})
    before, after = captured.get("before"), captured.get("after")
    require(isinstance(before, dict) and before and before == after,
            "current gate lacks unchanged execution-time input hashes")
    require(Path(captured.get("sourceRoot", "")).resolve() == snapshot,
            "execution-time source root does not identify the retained snapshot")
    workspace = Path(record["environment"]["workspace"]).resolve()
    path = workspace / "source-inputs-v1.json"
    artifacts = [item for item in record.get("artifacts", [])
                 if item.get("path") == "source-inputs-v1.json"]
    require(len(artifacts) == 1 and path.is_file() and
            digest(path) == artifacts[0].get("sha256") and read(path) == captured,
            "execution-time source hashes lack a record-hashed artifact")
    require(all(before.get(name) == value for name, value in selected.items()),
            "gate execution-time input hashes are missing or stale")


def validate_complete_hashes(recorded, expected):
    require(recorded == expected, "Clang source hash inventory is incomplete or stale")


def raw_output(value):
    data = base64.b64decode(value["base64"], validate=True)
    require(value.get("bytes") == len(data) and
            value.get("sha256") == hashlib.sha256(data).hexdigest(),
            "raw output hash/length mismatch")
    return data


def validate_sanitizers(workspace, root):
    import sanitizer_matrix as matrix
    report = read(workspace / "sanitizer-results.json")
    matrix.validate_inventory(root=root)
    expected = {(f"{case['group']}/{case['name']}", profile, sanitizer): case
                for case in matrix.CASES for profile in matrix.PROFILES
                for sanitizer in matrix.SANITIZERS}
    require(report.get("version") == 1 and report.get("status") == "passed" and
            report.get("gateId") == "l001-m2-sanitizers" and report.get("error") is None,
            "sanitizer report did not pass")
    require(report.get("profiles") == list(matrix.PROFILES) and
            report.get("sanitizers") == list(matrix.SANITIZERS),
            "sanitizer mode omitted")
    require(type(report.get("m2LocalCases")) is int and report["m2LocalCases"] > 0,
            "Section 24 suite has zero cases")
    require(report.get("sanitizedCases") == len(expected) and
            len(report.get("cases", [])) == len(expected), "sanitizer cases omitted")
    require(report.get("compilerSha256") == digest(workspace / "l001c"),
            "sanitizer compiler changed")
    seen = set()
    group_counts = {}
    for item in report["cases"]:
        key = (item.get("fixture"), item.get("profile"), item.get("sanitizer"))
        require(key in expected and key not in seen, "duplicate or unknown sanitizer case")
        seen.add(key)
        case = expected[key]
        fixture = root / "tests/fixtures" / case["group"] / (case["name"] + ".l001")
        stem = case["group"] + "-" + case["name"]
        require(item.get("sourceSha256") == digest(fixture) and
                item.get("generatedCSha256") == digest(workspace / "generated" / (stem + ".c")) and
                item.get("binarySha256") == digest(workspace / "generated" /
                    (stem + "-" + key[1] + "-" + key[2])), "sanitizer artifact changed")
        require(item.get("expectedStatus") == case["status"], "sanitizer expected status changed")
        matrix.check_execution(case, item.get("exitStatus"), raw_output(item["stdout"]),
                               raw_output(item["stderr"]))
        group_counts[case["group"]] = group_counts.get(case["group"], 0) + 1
    require(group_counts == report.get("fixtureGroups"), "sanitizer group counts disagree")
    logs = [json.loads(line) for line in
            (workspace / "sanitizer-logs.jsonl").read_text(encoding="utf-8").splitlines()]
    sections = [item for item in logs if item.get("step") == "section_24_matrix"]
    require(len(sections) == 1 and sections[0].get("exitStatus") == 0 and
            matrix.parse_m2_count(raw_output(sections[0]["stdout"])) == report["m2LocalCases"],
            "Section 24 log missing or count mismatch")
    for step in ("compile", "execute"):
        outcomes = [item for item in logs if item.get("step") == step]
        require(len(outcomes) == len(expected), "sanitizer raw command log omitted cases")
        found = set()
        for item in outcomes:
            key = (item.get("fixture"), item.get("profile"), item.get("sanitizer"))
            require(key in expected and key not in found, "sanitizer command log identity mismatch")
            found.add(key)
            require(isinstance(item.get("argv"), list) and item["argv"], "missing sanitizer argv")
            if step == "compile":
                require(item.get("exitStatus") == 0 and
                        "-fsanitize=" + matrix.SANITIZERS[key[2]] in item["argv"] and
                        matrix.PROFILES[key[1]] in item["argv"],
                        "generated program was not compiled in required sanitizer mode")
            else:
                matrix.check_execution(expected[key], item.get("exitStatus"),
                                       raw_output(item["stdout"]), raw_output(item["stderr"]))
    return {"generatedProgramCases": len(expected), "section24Cases": report["m2LocalCases"]}


def validate_matrix_observations(observations):
    import sanitizer_matrix as matrix
    import clang_parity as parity
    parity.validate_observations(observations,
        [item["group"] + "/" + item["name"] for item in matrix.CASES])
    for observation, case in zip(observations, matrix.CASES):
        for values in observation["profiles"].values():
            for outcome in values.values():
                matrix.check_execution(case, outcome["status"], raw_output(outcome["stdout"]),
                                       raw_output(outcome["stderr"]))


def validate_clang(workspace, root):
    import clang_parity as parity
    import doc_support
    summary = read(workspace / "summary.json")
    require(summary.get("version") == 1 and summary.get("status") == "passed",
            "Clang summary did not pass")
    suites = parity.registry(root)
    counts = {backend: parity.parse_suite_log(
        (workspace / (backend + "-suite.log")).read_text(encoding="utf-8"), suites)
        for backend in ("gcc", "clang")}
    require(counts["gcc"] == counts["clang"] and summary.get("suiteCounts") == counts,
            "Clang registered suite totals disagree")
    audited = parity.validate_traces(parity.read_trace(workspace / "gcc-native.jsonl"),
                                    parity.read_trace(workspace / "clang-native.jsonl"),
                                    parity.native_suites(root, suites))
    require(summary.get("nativeCompileCounts") == audited, "Clang native audit mismatch")
    observations = read(workspace / "observations.json")
    validate_matrix_observations(observations)
    require(summary.get("matrixCases") == len(observations) * 4,
            "Clang matrix count mismatch")
    diagnostics = read(workspace / "diagnostics.json")
    require(diagnostics and summary.get("diagnosticCases") == len(diagnostics),
            "Clang diagnostic comparisons omitted")
    for item in diagnostics:
        result = item.get("result", {})
        require(result.get("status") == 1 and result.get("diagnostics") and
                all(diagnostic.get("code") and diagnostic.get("span")
                    for diagnostic in result["diagnostics"]), "Clang diagnostic lacks code/span")
    expected_hashes = clang_inputs(workspace / "source")
    support_manifest = workspace / "source" / doc_support.MANIFEST
    require(support_manifest.is_file(), "Clang documentation support manifest is missing")
    doc_support.validate(workspace / "source", read(support_manifest), current_root=root)
    expected_hashes[doc_support.MANIFEST] = digest(support_manifest)
    origin = workspace / "source/snapshot-origin.json"
    if origin.exists():
        expected_hashes["snapshot-origin.json"] = digest(origin)
    identity = workspace / "source/source-snapshot-v1.json"
    if identity.exists():
        import source_privacy
        privacy = read(workspace / "source-privacy.json")
        require(source_privacy.validate(workspace / "source", pin=privacy.get("identitySha256")) == privacy
                and summary.get("sourcePrivacy") == privacy, "Clang source privacy binding mismatch")
        parent = source_privacy.validate(root)
        if parent["kind"] == "frozen-source":
            require(read(identity)["origin"].get("parentIdentitySha256") == parent["identitySha256"],
                    "Clang snapshot does not derive from reviewed parent")
        expected_hashes[source_privacy.IDENTITY] = digest(identity)
    validate_complete_hashes(summary.get("sourceHashes"), expected_hashes)
    return {"suitesPerBackend": len(suites), "checksPerBackend": sum(counts["gcc"].values()),
            "matrixCases": len(observations) * 4, "diagnosticCases": len(diagnostics)}


def validate_current_gate(gate, record, root, snapshot):
    workspace = Path(record["environment"]["workspace"]).resolve()
    expected_snapshot = workspace / "source" if gate == "l001-clang-lld" else workspace
    require(snapshot == expected_snapshot, "gate snapshot is not its recorded workspace")
    production = compare_inputs(root, snapshot, PRODUCTION)
    selected = required_gate_inputs(root, gate)
    require(selected == required_gate_inputs(snapshot, gate),
            "current required inputs differ from gate snapshot: " + gate)
    if gate != "l001-clang-lld":
        plan = read(root / "tests/external" / PLAN_NAMES[gate])
        require(record.get("plannedCommands") == [item["argv"] for item in plan["commands"]] and
                record.get("plannedArtifacts") == plan["artifacts"] + ["source-inputs-v1.json"] and
                [(item.get("name"), item.get("argv")) for item in record.get("toolVersions", [])] ==
                [(item["name"], item["argv"]) for item in plan["tools"]],
                "gate evidence omitted or changed a required command, artifact or tool probe")
    if gate == "l001-clang-lld":
        import doc_support
        selected[doc_support.MANIFEST] = digest(snapshot / doc_support.MANIFEST)
        if (snapshot / "source-snapshot-v1.json").exists():
            selected["source-snapshot-v1.json"] = digest(snapshot / "source-snapshot-v1.json")
        detail = validate_clang(workspace, root)
    elif gate == "l001-m2-sanitizers":
        detail = validate_sanitizers(workspace, root)
    elif gate == "l001-runtime-measurements":
        import runtime_measurements as runtime
        report = runtime.validate_existing(workspace)
        detail = {"workloads": len({item["workload"] for item in report["cases"]}),
                  "samples": report["sampleCount"], "resultClass": report["resultClass"]}
    else:
        detail = {"presets": ["debug", "release", "sanitizer"]}
    validate_input_snapshot(record, snapshot, selected)
    return {"productionInputHashes": production, **detail}


def validate_remote_gate(gate, record, root, index):
    import ci_gate
    workspace = Path(record["environment"]["workspace"]).resolve()
    summary = read(workspace / "summary.json")
    repository, run_id, revision = (summary.get("repository"), summary.get("runId"), summary.get("revision"))
    require(isinstance(repository, str) and type(run_id) is int and
            isinstance(revision, str) and re.fullmatch(r"[0-9a-f]{40}", revision),
            "current CI evidence lacks repository/run/exact revision")
    require(ci_gate.local_revision(root, repository) == revision,
            "CI revision does not match a clean current checkout")
    run, jobs = read(workspace / "run.json"), read(workspace / "jobs.json")
    log = (workspace / "job.log").read_text(encoding="utf-8")
    if gate == "l001-windows-scope":
        import windows_gate
        matrix = workspace / "matrix"
        checked = windows_gate.validate_windows_ci(run, jobs, log, read(matrix / "report.json"),
                                                   matrix, repository, run_id, revision)
        require(index.get("windowsApprovedTargetScope") == checked["scope"],
                "Windows verified target/toolchain scope needs explicit owner approval")
    else:
        import clang_parity
        checked = ci_gate.validate_ci(run, jobs, log, repository, run_id, revision)
        # Actions prefixes lines with timestamps; preserve just the aggregate's
        # exact counted lines, then apply the same complete-registry parser.
        counted = []
        for line in log.splitlines():
            for marker in ("suite passed: ", "L001_TOTAL_CASES="):
                if marker in line:
                    counted.append(line[line.index(marker):])
                    break
        clang_parity.parse_suite_log("\n".join(counted), clang_parity.registry(root))
    require(summary == checked, "retained CI summary differs from independently checked facts")
    return {"revision": revision, "runUrl": checked["runUrl"],
            "totalCases": checked["totalCases"], "scope": checked.get("scope", "Linux GCC clean checkout")}


def validate_capabilities(index, root, windows_verified=False):
    path = checked_file(root, index.get("capabilitiesPath"), index.get("capabilitiesSha256"))
    value = read(path)
    require(value == read(root / "schemas/capabilities-v1.json"),
            "capability report differs from compiler capability definition")
    unsupported = value.get("unsupported", [])
    require(("windows_target" in unsupported or windows_verified) and "formal_verification" in unsupported,
            "capabilities overclaim Windows or proof support")
    verification = value.get("verification", {})
    require(verification.get("full_baseline") == "not_implemented", "capabilities claim full baseline")
    for key in ("clang_lld_gate", "m2_sanitizer_full_gate", "windows_build_gate",
                "clean_checkout_ci", "agent_provider_benchmark", "runtime_memory_benchmark"):
        require(verification.get(key) == "consult_snapshot_evidence",
                f"capabilities must refer to scoped snapshot evidence: {key}")
    return {"path": str(path.relative_to(root)), "sha256": digest(path)}


def validate_agent(index, root):
    log = checked_file(root, index.get("agentValidationLog"), index.get("agentValidationLogSha256"))
    text = log.read_text(encoding="utf-8")
    require(text.splitlines().count("EVIDENCE_GATE=l001-agent-evaluation:passed") == 1 and
            "EVIDENCE_GATE=l001-agent-evaluation:failed" not in text,
            "agent validation log did not pass")
    # This verification reads retained provider results and reruns local acceptance;
    # it does not make a provider call or spend funds.
    result = subprocess.run(["bash", str(root / "tests/external/agent-evaluation.sh")],
                            cwd=root, capture_output=True, text=True, timeout=1800, check=False)
    require(result.returncode == 0 and
            result.stdout.splitlines().count("EVIDENCE_GATE=l001-agent-evaluation:passed") == 1,
            "retained real-provider reports no longer validate")
    return {"validationLogSha256": digest(log), "revalidatedWithoutProviderCalls": True}


def validate_local_suite(path, root):
    import local_suite
    return local_suite.validate_receipt(path, root)


def validate_index(index, index_path, expected_root=ROOT):
    require(index.get("version") == 1, "unsupported reconciliation version")
    source = index.get("sourceRoot")
    require(isinstance(source, str) and source, "index needs sourceRoot")
    root = (Path(index_path).resolve().parent / source).resolve()
    require(root == Path(expected_root).resolve(), "index sourceRoot is not this project")
    require(index.get("windowsOwnerRequired") is True, "owner-required Windows scope was omitted")
    require(index.get("fullBaseline") is False, "index cannot claim the full language complete")
    catalog = read(ROOT / "tests/external/gates-v1.json")
    definitions = {item["id"]: item for item in catalog["gates"] if item["id"] != GATE}
    gates = index.get("gates")
    require(isinstance(gates, list) and len(gates) == len(definitions) and
            {item.get("id") for item in gates} == set(definitions),
            "missing, duplicate, or unknown external gate")
    local_path = resolve(root, index.get("localSuiteReceipt"))
    local = validate_local_suite(local_path, root)
    coverage = local.get("coverage", {})
    require(coverage.get("complete_aggregate") is True and coverage.get("backend") == "gcc" and
            type(coverage.get("suite_count")) is int and coverage["suite_count"] > 0 and
            type(coverage.get("total_cases")) is int and coverage["total_cases"] > 0,
            "local receipt is not a positive complete GCC aggregate")
    outcomes = []
    blockers = []
    for item in gates:
        gate = item["id"]
        require(item.get("verifierCommand") == definitions[gate]["verifierCommand"],
                f"verifier command mismatch: {gate}")
        scope = item.get("scope")
        require(scope in ("current_snapshot", "historical", "blocked"), "unknown evidence scope")
        if scope == "historical":
            require(gate in HISTORICAL_GATES, f"local gate requires current verification: {gate}")
        if scope == "blocked":
            require(isinstance(item.get("blocker"), str) and item["blocker"].strip(),
                    f"blocked gate needs an explicit reason: {gate}")
        else:
            require(item.get("recordPath") and item.get("recordSha256"), "gate evidence missing")
        record = None
        if item.get("recordPath"):
            path = checked_file(root, item["recordPath"], item.get("recordSha256"))
            record = read(path)
            evidence.validate_record(record, gate, record.get("status"))
        detail = {}
        if scope == "current_snapshot":
            require(record.get("status") == "passed", "current gate is not passed")
            if gate in LOCAL_GATES:
                snapshot = resolve(root, item.get("snapshotPath"))
                detail = validate_current_gate(gate, record, root, snapshot)
            else:
                require(gate in ("l001-clean-ci", "l001-windows-scope"),
                        "provider evidence must retain its frozen historical scope")
                detail = validate_remote_gate(gate, record, root, index)
        elif gate != "l001-agent-evaluation":
            blockers.append({"id": gate, "reason": item.get("blocker") or
                             "Historical evidence does not verify the latest source snapshot."})
        if gate == "l001-agent-evaluation":
            require(scope == "historical" and record is not None and record.get("status") == "passed",
                    "B08 needs passed retained real-provider evidence")
            detail = validate_agent(index, root)
        outcomes.append({"id": gate, "scope": scope,
                         "recordStatus": record.get("status") if record else "unrun",
                         "latestTreePassed": scope == "current_snapshot", **detail})
    ready = not blockers and all(item["latestTreePassed"] for item in outcomes
                                if item["id"] in LOCAL_GATES)
    capabilities = validate_capabilities(index, root,
        windows_verified=any(item["id"] == "l001-windows-scope" and item["latestTreePassed"]
                             for item in outcomes))
    return {"version": 1, "gateId": GATE, "auditValid": True,
            "baselineReady": ready, "fullBaseline": False, "windowsOwnerRequired": True,
            "status": "passed" if ready else "blocked", "sourceRoot": str(root),
            "indexSha256": digest(index_path), "localSuiteReceiptSha256": digest(local_path),
            "localSuite": coverage, "capabilities": capabilities, "gates": outcomes,
            "blockers": blockers,
            "scope": "Input-hashed local snapshot audit; no self-hosting, native linker, proof, or universal performance claim."}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--index", type=Path, default=DEFAULT_INDEX)
    parser.add_argument("--report", type=Path)
    parser.add_argument("--allow-blocked", action="store_true")
    args = parser.parse_args(argv)
    try:
        result = validate_index(read(args.index), args.index)
    except Exception as exc:
        # Gate helpers have distinct exception types. All validation failures
        # remain data and fail closed; interrupts and SystemExit are not caught.
        result = {"version": 1, "gateId": GATE, "auditValid": False,
                  "baselineReady": False, "fullBaseline": False, "status": "failed",
                  "error": str(exc)}
    if args.report:
        require(not args.report.exists(), "refusing to overwrite retained reconciliation report")
        evidence.write_json_atomic(args.report, result)
    print(json.dumps(result, sort_keys=True))
    if result.get("baselineReady") is True and result.get("auditValid") is True:
        print(f"EVIDENCE_GATE={GATE}:passed")
        return 0
    print(f"EVIDENCE_GATE={GATE}:failed")
    if args.allow_blocked and result.get("auditValid") is True:
        print("RECONCILIATION_AUDIT=valid;BASELINE_READINESS=blocked")
        return 0
    return 1


if __name__ == "__main__":
    sys.exit(main())
