#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline study-plan/scoring checks; no provider, credential or budget access."""
from copy import deepcopy
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "benchmarks/agent"))
import pilot_study as pilot


def record(item, passed=True, kind="mock"):
    return {"id": item["id"], "item": deepcopy(item), "evidence_kind": kind,
            "rounds": [{"index": 0, "usage": {"prompt_tokens": 100, "completion_tokens": 50,
                                               "reasoning_tokens": 25, "cost_in_usd_ticks": 1000000},
                        "adapter_wall_ms": 100, "feedback_source": "none", "feedback_bytes": 0,
                        "public_checks_passed": passed}],
            "trial_wall_ms": 200, "setup_ms": 10, "reference_load_ms": 10, "checker_wall_ms": 80,
            "first_attempt_hidden_passed": passed, "expected_cases_per_profile": 5,
            "hidden_profiles": [{"profile": name, "status": "passed" if passed else "failed",
                                 "completed_cases": 5 if passed else 0, "exit_status": 0 if passed else 1}
                                for name in ("debug", "release")]}


class StudyTests(unittest.TestCase):
    def setUp(self):
        self.study = pilot.load()
        self.items = pilot.plan(self.study)
        self.network = patch("urllib.request.OpenerDirector.open", side_effect=AssertionError("offline test called network"))
        self.network.start()
        self.addCleanup(self.network.stop)

    def rejected(self, function, *args):
        with self.assertRaises(pilot.StudyError):
            function(*args)

    def test_catalogue_has_all_families_and_task_numbers(self):
        self.assertEqual(len(self.study["tasks"]), 24)
        self.assertEqual({t["family"] for t in self.study["tasks"]}, pilot.FAMILIES)
        self.assertEqual({int(t["id"][1:3]) for t in self.study["tasks"]}, set(range(1, 25)))

    def test_non_object_documents_rejected(self):
        self.rejected(pilot.validate, [])
        self.study["tasks"][0] = []
        self.rejected(pilot.validate, self.study)

    def test_all_tasks_are_multi_file_and_have_boundary_requirements(self):
        for task in self.study["tasks"]:
            self.assertGreaterEqual(len(task["layout"]), 3)
            self.assertGreaterEqual(len(task["qualification_cases"]), 4)
            self.assertTrue(task["seeded_defect"])

    def test_plan_complete_unique_and_deterministic(self):
        self.assertEqual(len(self.items), 360)
        self.assertEqual(len({i["id"] for i in self.items}), 360)
        self.assertEqual(self.items, pilot.plan(self.study))
        for task in self.study["tasks"]:
            for language in pilot.LANGUAGES:
                rows = [i for i in self.items if i["task"] == task["id"] and i["language"] == language]
                self.assertEqual(len(rows), 5)
                self.assertEqual({i["repeat"] for i in rows}, set(range(1, 6)))

    def test_language_position_is_counterbalanced(self):
        for repeat in range(1, 6):
            rows = [i for i in self.items if i["repeat"] == repeat]
            for position in range(3):
                for language in pilot.LANGUAGES:
                    self.assertEqual(sum(i["language"] == language for i in rows[position::3]), 8)

    def test_sessions_are_fresh_not_shared_between_trials(self):
        self.assertEqual(len({i["session_id"] for i in self.items}), 360)
        self.assertTrue(all(i["id"] == i["session_id"] for i in self.items))
        self.assertEqual(sum(i["max_generation_calls"] for i in self.items), 1080)

    def test_duplicate_task_rejected(self):
        self.study["tasks"][1] = deepcopy(self.study["tasks"][0])
        self.rejected(pilot.validate, self.study)

    def test_unsafe_paths_rejected(self):
        self.study["tasks"][0]["layout"][0] = "api/../../.env.xai"
        self.rejected(pilot.validate, self.study)

    def test_mid_study_resource_changes_rejected(self):
        self.study["limits"]["generation_calls_per_trial"] = 4
        self.rejected(pilot.validate, self.study)

    def test_missing_family_rejected(self):
        for task in self.study["tasks"]:
            if task["family"] == "checked_numeric":
                task["family"] = "array_algorithms"
        self.rejected(pilot.validate, self.study)

    def test_missing_or_duplicate_fixture_seeds_rejected(self):
        self.study["fixture_seeds"][0] = self.study["fixture_seeds"][1]
        self.rejected(pilot.validate, self.study)

    def test_readiness_never_promotes_draft_to_live_evidence(self):
        ready = pilot.readiness(self.study)
        self.assertEqual(ready["provider_work"], "unrun")
        self.assertFalse(ready["ready_for_paid_execution"])
        self.assertEqual(len(ready["pending_fixture_tasks"]), 24)
        self.study["review_status"] = "approved"
        for task in self.study["tasks"]:
            task.update(fixture_status="qualified", qualification_record="fabricated.json")
        self.assertFalse(pilot.readiness(self.study)["ready_for_paid_execution"])

    def test_prepare_snapshots_and_refuses_overwrite(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="study-test-") as tmp:
            output = Path(tmp) / "plan"
            value = pilot.prepare(output)
            self.assertEqual(value["trials"], 360)
            self.assertEqual(value["evidence_kind"], "unrun_plan")
            self.assertEqual((output / "study-snapshot.json").read_bytes(), pilot.STUDY.read_bytes())
            before = (output / "plan.json").read_bytes()
            self.rejected(pilot.prepare, output)
            self.assertEqual((output / "plan.json").read_bytes(), before)

    def test_prepare_rejects_external_directory(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.rejected(pilot.prepare, Path(tmp) / "study")

    def test_prepare_rejects_symlink_ancestor(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="study-test-") as tmp:
            directory = Path(tmp)
            (directory / "actual").mkdir()
            (directory / "link").symlink_to(directory / "actual", target_is_directory=True)
            self.rejected(pilot.prepare, directory / "link" / "study")

    def test_positive_trial_scores_all_cost_and_tokens(self):
        result = pilot.trial_score(record(self.items[0]), self.study["limits"])
        self.assertTrue(result["passed"])
        self.assertEqual(result["tokens"], 175)
        self.assertEqual(result["cost_in_usd_ticks"], 1000000)

    def test_repair_round_retains_failed_attempt_cost(self):
        value = record(self.items[0])
        value["first_attempt_hidden_passed"] = False
        value["rounds"][0]["public_checks_passed"] = False
        second = deepcopy(value["rounds"][0])
        second.update(index=1, feedback_source="compiler", feedback_bytes=200, public_checks_passed=True)
        value["rounds"].append(second)
        value["trial_wall_ms"] += second["adapter_wall_ms"]
        result = pilot.trial_score(value, self.study["limits"])
        self.assertTrue(result["passed"])
        self.assertFalse(result["first_attempt_passed"])
        self.assertEqual(result["tokens"], 350)
        self.assertEqual(result["cost_in_usd_ticks"], 2000000)
        self.assertEqual(result["generation_calls"], 2)

    def test_hidden_feedback_rejected(self):
        value = record(self.items[0])
        value["rounds"][0]["feedback_source"] = "hidden_acceptance"
        self.rejected(pilot.trial_score, value, self.study["limits"])

    def test_zero_or_partial_pass_rejected(self):
        for count in (0, 4):
            value = record(self.items[0])
            value["hidden_profiles"][0]["completed_cases"] = count
            self.rejected(pilot.trial_score, value, self.study["limits"])

    def test_missing_release_profile_rejected(self):
        value = record(self.items[0])
        value["hidden_profiles"].pop()
        self.rejected(pilot.trial_score, value, self.study["limits"])

    def test_failed_profile_cannot_claim_positive_exit(self):
        value = record(self.items[0])
        value["hidden_profiles"][0]["exit_status"] = 1
        self.rejected(pilot.trial_score, value, self.study["limits"])

    def test_missing_token_or_cost_accounting_rejected(self):
        for name in ("prompt_tokens", "completion_tokens", "reasoning_tokens", "cost_in_usd_ticks"):
            value = record(self.items[0])
            value["rounds"][0]["usage"].pop(name)
            self.rejected(pilot.trial_score, value, self.study["limits"])

    def test_setup_reference_and_failed_work_cannot_be_excluded(self):
        value = record(self.items[0])
        value["trial_wall_ms"] = value["rounds"][0]["adapter_wall_ms"]
        self.rejected(pilot.trial_score, value, self.study["limits"])

    def test_resource_excess_is_not_success(self):
        for key, new in (("trial_wall_ms", 600001), ("tokens", 40001)):
            value = record(self.items[0])
            value["first_attempt_hidden_passed"] = False
            if key == "tokens":
                value["rounds"][0]["usage"]["prompt_tokens"] = new
            else:
                value[key] = new
            self.assertFalse(pilot.trial_score(value, self.study["limits"])["passed"])

    def test_complete_mock_cannot_establish_provider_pass(self):
        records = [record(i) for i in self.items]
        result = pilot.analyze(self.study, records, bootstrap_samples=100)
        self.assertEqual(result["status"], "mock_only")
        self.assertFalse(result["external_gate_passed"])
        self.assertFalse(result["provider_evidence_verified"])
        for language in pilot.LANGUAGES:
            self.assertEqual(result["groups"][language]["passed"], 120)

    def test_unverified_live_labels_cannot_establish_provider_pass(self):
        result = pilot.analyze(self.study, [record(i, kind="unverified_live") for i in self.items], 100)
        self.assertEqual(result["status"], "unverified_live_not_evidence")
        self.assertFalse(result["external_gate_passed"])

    def test_partial_or_duplicate_trials_rejected(self):
        records = [record(i) for i in self.items]
        self.rejected(pilot.analyze, self.study, records[:-1], 100)
        records[-1] = deepcopy(records[0])
        self.rejected(pilot.analyze, self.study, records, 100)

    def test_mixed_mock_and_live_rejected(self):
        records = [record(i) for i in self.items]
        records[0]["evidence_kind"] = "unverified_live"
        self.rejected(pilot.analyze, self.study, records, 100)

    def test_trial_metadata_must_match_frozen_plan(self):
        records = [record(i) for i in self.items]
        records[0]["item"]["fixture_seed"] += 1
        self.rejected(pilot.analyze, self.study, records, 100)

    def test_zero_success_reports_no_cost_per_accepted_solution(self):
        result = pilot.analyze(self.study, [record(i, passed=False) for i in self.items], 100)
        for group in result["groups"].values():
            self.assertIsNone(group["cost_ticks_per_accepted_trial"])
            self.assertEqual(group["passed"], 0)

    def test_bootstrap_is_paired_by_task_and_deterministic(self):
        records = [record(i, passed=i["language"] == "l001" or i["repeat"] <= 3) for i in self.items]
        result = pilot.analyze(self.study, records, 100)
        self.assertEqual(result, pilot.analyze(self.study, records, 100))
        for interval in result["paired_task_intervals"].values():
            self.assertEqual(interval["task_clusters"], 24)
            self.assertAlmostEqual(interval["mean_paired_task_difference"], .4)
            self.assertEqual(interval["exploratory_95_percent_interval"], [.4, .4])


if __name__ == "__main__":
    result = unittest.TextTestRunner(verbosity=1).run(unittest.defaultTestLoader.loadTestsFromTestCase(StudyTests))
    if result.wasSuccessful() and result.testsRun > 0:
        print(f"L001_CASES={result.testsRun}")
        print("AGENT_STUDY_PROVIDER_WORK=unrun_preparation_only")
    sys.exit(0 if result.wasSuccessful() and result.testsRun > 0 else 1)
