#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted bounded fixture-only model workflow runner checks (l001-p10-workflow-fixture-runner)."""

from pathlib import Path
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PREP = ROOT / "benchmarks/model_prep"
sys.path.insert(0, str(PREP))

from evidence_validator import REQUIRED_STAGES  # noqa: E402
from workflow_runner import WorkflowRunnerError, run_workflow  # noqa: E402


def main():
    if not __debug__:
        raise SystemExit("model_workflow_runner checks require assertions; Python -O is not permitted")

    cases = 0
    with tempfile.TemporaryDirectory(prefix="l001-p10-wf-") as tmp_str:
        tmp = Path(tmp_str)

        # 1. Successful fixture-only 8-stage workflow retains commands/exits/artifacts & stays unrun for real models
        ok_res = run_workflow(tmp / "ok_run", mode="fixture_only")
        assert ok_res["valid"] is True
        assert ok_res["verdict"]["evidenceClass"] == "fixture_only"
        assert ok_res["verdict"]["realModelQualified"] is False
        assert ok_res["verdict"]["stageCount"] == 8
        assert ok_res["costs"]["realTrainingMs"] is None
        assert Path(ok_res["evidencePath"]).is_file()
        cases += 1

        def must_reject(label: str, fn):
            nonlocal cases
            try:
                fn()
            except WorkflowRunnerError:
                cases += 1
            else:
                raise AssertionError(f"workflow runner unexpectedly accepted fault: {label}")

        # 2. Real-backend mode must refuse absent C01-C04 decisions, approved API, lock, and B-MODEL-CPU verifier
        must_reject("real_backend_blocked", lambda: run_workflow(tmp / "real_blocked", mode="real_backend"))

        # 3. Failed stage propagates nonzero exit status
        must_reject(
            "failed_stage_exit",
            lambda: run_workflow(tmp / "fail_stage", stage_faults={"gradient_check": "fail_exit"}),
        )

        # 4. Missing stage (e.g. omitting gradient_check or single opaque train-everything shortcut)
        missing_stage = tuple(s for s in REQUIRED_STAGES if s != "gradient_check")
        must_reject("missing_stage", lambda: run_workflow(tmp / "miss_stage", stages_to_run=missing_stage))
        must_reject("opaque_train_only", lambda: run_workflow(tmp / "train_only", stages_to_run=("training",)))

        # 5. Out-of-order stages (inference before checkpoint_save_reload)
        reordered = list(REQUIRED_STAGES)
        reordered[5], reordered[6] = reordered[6], reordered[5]
        must_reject("out_of_order_stages", lambda: run_workflow(tmp / "reordered", stages_to_run=tuple(reordered)))

        # 6. Wrong upstream artifact link
        must_reject(
            "wrong_upstream_link",
            lambda: run_workflow(tmp / "bad_link", stage_faults={"training": "wrong_upstream_hash"}),
        )

        # 7. Stage timeout enforced cleanly
        must_reject(
            "stage_timeout",
            lambda: run_workflow(
                tmp / "timeout_stage",
                stage_faults={"forward_loss": "sleep_timeout"},
                stage_timeout_s=0.4,
            ),
        )

        # 8. Truncated / oversized log rejected
        must_reject(
            "truncated_log",
            lambda: run_workflow(
                tmp / "flood_stage",
                stage_faults={"heldout_evaluation": "flood_log"},
                max_log_bytes=4096,
            ),
        )

        # 9. Fake success (exit 0 with internal status=failed)
        must_reject(
            "fake_success_status",
            lambda: run_workflow(tmp / "bad_status0", stage_faults={"inference": "bad_status_exit0"}),
        )

        # 10. Fake real-backend qualification claim emitted by a stage
        must_reject(
            "fake_real_pass_stage",
            lambda: run_workflow(tmp / "fake_real", stage_faults={"native_deployment": "fake_real_pass"}),
        )

    assert cases > 0
    print("Model workflow runner: 8-stage fixture-only execution, real-backend guard and fault injections passed")
    print(f"L001_CASES={cases}")


if __name__ == "__main__":
    main()
