#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline study planning and exploratory scoring. Never calls a provider."""
import argparse
import hashlib
import json
from pathlib import Path
import random
import re
import shutil
import statistics
import sys

ROOT = Path(__file__).resolve().parents[2]
STUDY = ROOT / "benchmarks/agent/pilot-study.json"
LANGUAGES = ("l001", "python", "cpp")
FAMILIES = {
    "checked_numeric", "array_algorithms", "search_and_sort",
    "filesystem_and_errors", "interface_refactoring",
    "ownership_and_repair", "record_array_simulation",
}


class StudyError(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise StudyError(message)


def integer(value, name, minimum=0):
    require(type(value) is int and value >= minimum, "invalid " + name)
    return value


def load(path=STUDY):
    require(path.is_file() and not path.is_symlink(), "missing/unsafe study document")
    value = json.loads(path.read_text())
    validate(value)
    return value


def validate(value):
    require(isinstance(value, dict), "study must be an object")
    require(value.get("version") == 1 and value.get("study_id") == "l001-agent-pilot-v1",
            "unrecognized study revision; changed protocols need a new study")
    require(value.get("languages") == list(LANGUAGES) and value.get("repeats") == 5,
            "pilot requires three languages and five repetitions")
    require(value.get("review_status") in ("pending", "approved"), "missing review state")
    require(value.get("contexts") == ["fresh_per_trial", "within_trial_repair_only"],
            "cross-trial context reuse is not an independent attempt")
    seeds = value.get("fixture_seeds")
    require(isinstance(seeds, list) and len(seeds) == 5 and len(set(seeds)) == 5,
            "five distinct fixture seeds required")
    for seed in seeds:
        integer(seed, "fixture seed", 1)
    integer(value.get("order_seed"), "order seed", 1)
    limits = value.get("limits", {})
    expected = {"generation_calls_per_trial": 3, "total_tokens_per_trial": 40000,
                "wall_seconds_per_trial": 600, "feedback_bytes_per_round": 8192,
                "source_bytes_per_file": 32768, "files_per_task": 6}
    require(limits == expected, "resource protocol differs; do not change limits mid-study")
    for name in ("primary_metric", "uncertainty", "feedback_policy", "stop_policy", "fixture_policy"):
        require(isinstance(value.get(name), str) and bool(value[name].strip()), "missing " + name)
    tasks = value.get("tasks")
    require(isinstance(tasks, list) and len(tasks) == 24, "24 distinct task contracts required")
    ids = set()
    for task in tasks:
        require(isinstance(task, dict), "task must be an object")
        ident = task.get("id")
        require(isinstance(ident, str) and re.fullmatch(r"p[0-9]{2}-[a-z0-9-]+", ident)
                and ident not in ids, "invalid/duplicate task identity")
        ids.add(ident)
        require(task.get("family") in FAMILIES and task.get("mode") in ("implement", "repair", "refactor"),
                "unreviewed task family/mode")
        for name in ("contract", "api", "seeded_defect"):
            require(isinstance(task.get(name), str) and bool(task[name].strip()), "missing task " + name)
        layout = task.get("layout")
        require(isinstance(layout, list) and 3 <= len(layout) <= limits["files_per_task"]
                and len(set(layout)) == len(layout), "multi-file task layout required")
        require(all(isinstance(name, str) and re.fullmatch(r"api/[a-z][a-z0-9_]*", name)
                    for name in layout), "unsafe module path")
        cases = task.get("qualification_cases")
        require(isinstance(cases, list) and len(cases) >= 4
                and all(isinstance(case, str) and case.strip() for case in cases),
                "missing boundary/error qualification requirements")
        require(task.get("fixture_status") in ("pending", "qualified"), "invalid fixture state")
        if task["fixture_status"] == "qualified":
            require(isinstance(task.get("qualification_record"), str), "qualification needs an evidence path")
    require({task["family"] for task in tasks} == FAMILIES, "missing task family")
    require({int(task["id"][1:3]) for task in tasks} == set(range(1, 25)), "task numbering differs")


def plan(study):
    validate(study)
    items = []
    for repeat, fixture_seed in enumerate(study["fixture_seeds"], 1):
        tasks = list(study["tasks"])
        random.Random(study["order_seed"] + repeat).shuffle(tasks)
        for index, task in enumerate(tasks):
            shift = (index + repeat - 1) % len(LANGUAGES)
            order = LANGUAGES[shift:] + LANGUAGES[:shift]
            for language in order:
                ident = f"{task['id']}-{language}-r{repeat}-s{fixture_seed}"
                items.append({"id": ident, "task": task["id"], "family": task["family"],
                              "mode": task["mode"], "language": language, "repeat": repeat,
                              "fixture_seed": fixture_seed, "session_id": ident,
                              "max_generation_calls": study["limits"]["generation_calls_per_trial"]})
    return items


def readiness(study):
    validate(study)
    pending = [task["id"] for task in study["tasks"] if task["fixture_status"] != "qualified"]
    return {"provider_work": "unrun", "ready_for_paid_execution": False,
            "review_status": study["review_status"], "pending_fixture_tasks": pending,
            "blockers": ["explicit additional spending/data-sharing approval not attached",
                         "real-provider repair adapter and full evidence validator not qualified",
                         "independent task/acceptance review not recorded",
                         "all-language reference solutions and seeded-bug qualification not recorded"],
            "scope": "offline preparation only; a plan or mock cannot pass an external gate"}


def qualified_readiness(study, index_path, compiler):
    import pilot_fixture_index
    index = json.loads(index_path.read_text())
    require(index.get("study_sha256") == hashlib.sha256(STUDY.read_bytes()).hexdigest()
            and study == load(STUDY), "qualification belongs to a different frozen study")
    local = pilot_fixture_index.validate(index, compiler)
    value = readiness(study)
    value["draft_pending_fixture_tasks"] = value["pending_fixture_tasks"]
    value["pending_fixture_tasks"] = []
    value["local_fixture_qualification"] = local
    value["blockers"].remove("all-language reference solutions and seeded-bug qualification not recorded")
    return value


def prepare(output, source=STUDY):
    study = load(source)
    output = Path(output)
    require(not output.exists() and not output.is_symlink(), "output already exists; no overwrite")
    resolved = output.resolve()
    require(resolved.is_relative_to(ROOT / "build") and resolved != ROOT / "build",
            "study outputs must use a new project build/ directory")
    for parent in (output, *output.parents):
        require(not parent.is_symlink(), "symlinked output ancestor rejected")
        if parent.resolve() == ROOT:
            break
    items = plan(study)
    value = {"version": 1, "study_id": study["study_id"], "evidence_kind": "unrun_plan",
             "study_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
             "trials": len(items), "maximum_generation_calls": sum(i["max_generation_calls"] for i in items),
             "limits": study["limits"], "readiness": readiness(study), "items": items}
    resolved.mkdir(parents=True, exist_ok=False)
    shutil.copyfile(source, resolved / "study-snapshot.json")
    with (resolved / "plan.json").open("x") as stream:
        json.dump(value, stream, indent=2, sort_keys=True)
        stream.write("\n")
    return value


def percentile(ordered, fraction):
    position = fraction * (len(ordered) - 1)
    low = int(position)
    high = min(low + 1, len(ordered) - 1)
    return ordered[low] + (ordered[high] - ordered[low]) * (position - low)


def trial_score(record, limits):
    require(record.get("evidence_kind") in ("mock", "unverified_live"),
            "scorer requires explicit mock/unverified provenance; it does not authenticate providers")
    rounds = record.get("rounds")
    require(isinstance(rounds, list) and 1 <= len(rounds) <= limits["generation_calls_per_trial"],
            "missing/excess generation rounds")
    tokens = 0
    cost = 0
    for index, item in enumerate(rounds):
        require(item.get("index") == index, "repair rounds must be contiguous from zero")
        usage = item.get("usage", {})
        tokens += sum(integer(usage.get(name), name) for name in
                      ("prompt_tokens", "completion_tokens", "reasoning_tokens"))
        cost += integer(usage.get("cost_in_usd_ticks"), "reported cost ticks")
        integer(item.get("adapter_wall_ms"), "model wall time")
        require(item.get("feedback_source") in ("none", "compiler", "public_smoke"),
                "hidden acceptance must not be repair feedback")
        if index == 0:
            require(item["feedback_source"] == "none", "initial attempt cannot receive repair feedback")
        integer(item.get("feedback_bytes"), "feedback bytes")
        require(item["feedback_bytes"] <= limits["feedback_bytes_per_round"], "feedback exceeds limit")
        require(index != 0 or item["feedback_bytes"] == 0, "initial feedback must be empty")
        require(index == 0 or item["feedback_source"] != "none", "repair needs recorded public feedback")
        require(type(item.get("public_checks_passed")) is bool, "missing public feedback outcome")
    wall = integer(record.get("trial_wall_ms"), "trial wall time")
    setup = integer(record.get("setup_ms"), "setup time")
    reference = integer(record.get("reference_load_ms"), "reference-loading time")
    checker = integer(record.get("checker_wall_ms"), "checker time")
    require(wall >= setup + reference + checker + sum(i["adapter_wall_ms"] for i in rounds),
            "trial wall time excludes recorded work")
    require(type(record.get("first_attempt_hidden_passed")) is bool, "missing first-attempt outcome")
    expected = integer(record.get("expected_cases_per_profile"), "required hidden cases", 1)
    profiles = record.get("hidden_profiles")
    require(isinstance(profiles, list) and len(profiles) == 2
            and [p.get("profile") for p in profiles] == ["debug", "release"], "both hidden profiles required")
    for profile in profiles:
        require(profile.get("status") in ("passed", "failed", "infrastructure_failed"), "unknown hidden status")
        integer(profile.get("completed_cases"), "completed cases")
        require(profile["completed_cases"] <= expected, "hidden case count exceeds required coverage")
        require(type(profile.get("exit_status")) is int, "missing profile exit")
        if profile["status"] == "passed":
            require(profile["exit_status"] == 0 and profile["completed_cases"] == expected,
                    "fabricated/zero/partial positive profile")
    resource_ok = tokens <= limits["total_tokens_per_trial"] and wall <= limits["wall_seconds_per_trial"] * 1000
    success = resource_ok and all(p["status"] == "passed" for p in profiles)
    require(not record["first_attempt_hidden_passed"] or success,
            "first-attempt pass cannot conflict with final failure")
    return {"passed": success, "first_attempt_passed": record["first_attempt_hidden_passed"],
            "tokens": tokens, "cost_in_usd_ticks": cost, "generation_calls": len(rounds),
            "wall_ms": wall, "resource_limits_met": resource_ok,
            "infrastructure_failed": any(p["status"] == "infrastructure_failed" for p in profiles)}


def analyze(study, records, bootstrap_samples=2000):
    expected = plan(study)
    require(isinstance(records, list) and len(records) == len(expected),
            "incomplete study; do not extrapolate missing trials")
    require(100 <= integer(bootstrap_samples, "bootstrap repetitions") <= 10000, "bootstrap bound differs")
    by_id = {}
    for record in records:
        ident = record.get("id")
        require(isinstance(ident, str) and ident not in by_id, "duplicate/missing trial identity")
        by_id[ident] = record
    require(set(by_id) == {i["id"] for i in expected}, "omitted/extra study trial")
    scored = []
    for item in expected:
        record = by_id[item["id"]]
        require(record.get("item") == item, "trial dimensions differ from frozen plan")
        scored.append((item, trial_score(record, study["limits"])))
    kinds = {record["evidence_kind"] for record in records}
    require(len(kinds) == 1, "mock/live outcomes cannot be merged")
    groups = {}
    for language in LANGUAGES:
        rows = [score for item, score in scored if item["language"] == language]
        accepted = sum(row["passed"] for row in rows)
        cost = sum(row["cost_in_usd_ticks"] for row in rows)
        groups[language] = {"trials": len(rows), "passed": accepted, "pass_fraction": accepted / len(rows),
                            "first_attempt_passed": sum(row["first_attempt_passed"] for row in rows),
                            "total_reported_tokens": sum(row["tokens"] for row in rows),
                            "cost_in_usd_ticks": cost,
                            "cost_ticks_per_accepted_trial": cost / accepted if accepted else None,
                            "median_trial_wall_ms": statistics.median(row["wall_ms"] for row in rows),
                            "generation_calls": sum(row["generation_calls"] for row in rows)}
    task_means = {}
    for language in LANGUAGES:
        task_means[language] = {task["id"]: statistics.mean(
            score["passed"] for item, score in scored
            if item["language"] == language and item["task"] == task["id"])
            for task in study["tasks"]}
    intervals = {}
    for baseline in ("python", "cpp"):
        differences = [task_means["l001"][task["id"]] - task_means[baseline][task["id"]]
                       for task in study["tasks"]]
        rng = random.Random(study["order_seed"])
        samples = sorted(statistics.mean(rng.choices(differences, k=len(differences)))
                         for _ in range(bootstrap_samples))
        intervals[baseline] = {"mean_paired_task_difference": statistics.mean(differences),
                               "exploratory_95_percent_interval": [percentile(samples, .025), percentile(samples, .975)],
                               "task_clusters": len(differences), "bootstrap_samples": bootstrap_samples,
                               "note": "related task families, model variance and finite repeats limit interpretation"}
    return {"version": 1, "study_id": study["study_id"], "evidence_kind": next(iter(kinds)),
            "external_gate_passed": False, "provider_evidence_verified": False,
            "status": "mock_only" if kinds == {"mock"} else "unverified_live_not_evidence",
            "infrastructure_failures": sum(s["infrastructure_failed"] for _, s in scored),
            "groups": groups, "paired_task_intervals": intervals,
            "limitations": "exploratory scoring only; fixtures, provider provenance and independent review need separate validation"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--study", type=Path, default=STUDY)
    commands = parser.add_subparsers(dest="command", required=True)
    status = commands.add_parser("status")
    status.add_argument("--qualification-index", type=Path)
    status.add_argument("--compiler", type=Path)
    planner = commands.add_parser("prepare")
    planner.add_argument("--output", type=Path, required=True)
    scorer = commands.add_parser("analyze")
    scorer.add_argument("--records", type=Path, required=True)
    args = parser.parse_args()
    try:
        if args.command == "prepare":
            value = prepare(args.output, args.study)
            print(json.dumps({"trials": value["trials"], "maximum_generation_calls": value["maximum_generation_calls"],
                              "study_sha256": value["study_sha256"], "readiness": value["readiness"]}))
        elif args.command == "status":
            require(bool(args.qualification_index) == bool(args.compiler),
                    "qualification index and compiler must be supplied together")
            study = load(args.study)
            value = qualified_readiness(study, args.qualification_index, args.compiler) if args.qualification_index else readiness(study)
            print(json.dumps(value))
        else:
            print(json.dumps(analyze(load(args.study), json.loads(args.records.read_text()))))
        return 0
    except (StudyError, OSError, ValueError, KeyError, TypeError) as error:
        print(json.dumps({"status": "failed", "error": str(error)}), file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
