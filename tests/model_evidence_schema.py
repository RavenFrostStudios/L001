#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted schema and semantic checks for backend-neutral model evidence (l001-p10-model-evidence-schema)."""

import copy
import hashlib
import json
from pathlib import Path
import platform
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PREP = ROOT / "benchmarks/model_prep"
sys.path.insert(0, str(PREP))

from evidence_validator import (  # noqa: E402
    REQUIRED_OWNER_BLOCKERS,
    REQUIRED_STAGES,
    ModelEvidenceError,
    validate_model_evidence,
)


def _h(label: str) -> str:
    return hashlib.sha256(label.encode("utf-8")).hexdigest()


def make_fixture_evidence() -> dict:
    stages = []
    for name in REQUIRED_STAGES:
        stages.append({
            "name": name,
            "status": "fixture_passed",
            "argv": ["python3", "fixture_stage_helper.py", "--stage", name],
            "exitStatus": 0,
            "metrics": {"deterministicCheck": 1, "loss": 0.25},
            "artifacts": [{"path": f"artifacts/{name}.json", "bytes": 128, "sha256": _h(name)}],
        })
    return {
        "version": 1,
        "kind": "model-authoring-evidence",
        "evidenceClass": "fixture_only",
        "realModelQualified": False,
        "overallStatus": "fixture_passed",
        "backendSelected": False,
        "unresolvedOwnerInputs": list(REQUIRED_OWNER_BLOCKERS),
        "source": {
            "compilerVersion": "l001c 0.1.0-m1",
            "compilerSha256": _h("compiler"),
            "sourceManifestSha256": _h("manifest"),
        },
        "nativeLibrary": None,
        "environment": {
            "system": platform.system(),
            "machine": platform.machine(),
            "platform": platform.platform(),
            "pythonVersion": platform.python_version(),
            "cBackend": "gcc",
        },
        "experiment": {
            "experimentId": "fixture-exp-01",
            "seed": 20261120,
            "dtype": "fixture_rational",
            "shapes": {"X": [3, 2], "W": [2, 2]},
            "tolerancePolicyVersion": "grad-policy-v1",
            "tolerancePolicySha256": _h("policy"),
        },
        "stages": stages,
        "scopeLimits": [
            "Evidence format validation only; no backend, tensor API, or real training has been executed."
        ],
    }


def main():
    if not __debug__:
        raise SystemExit("model_evidence_schema checks require assertions; Python -O is not permitted")

    cases = 0
    with tempfile.TemporaryDirectory(prefix="l001-p10-ev-") as tmp_str:
        tmp = Path(tmp_str)
        base = make_fixture_evidence()

        # 1. Valid fixture_only record accepted strictly with realModelQualified=False
        p_fix = tmp / "valid_fixture.json"
        p_fix.write_text(json.dumps(base, indent=2), encoding="utf-8")
        v1 = validate_model_evidence(p_fix)
        assert v1["valid"] is True and v1["evidenceClass"] == "fixture_only"
        assert v1["realModelQualified"] is False and v1["backendSelected"] is False
        cases += 1

        # 2. Valid blocked record accepted explicitly as blocked/unrun
        blocked = copy.deepcopy(base)
        blocked["evidenceClass"] = "blocked"
        blocked["overallStatus"] = "blocked"
        for s in blocked["stages"]:
            s["status"] = "blocked"
            s["argv"] = []
            s["exitStatus"] = None
            s["metrics"] = {}
            s["artifacts"] = []
        p_blk = tmp / "valid_blocked.json"
        p_blk.write_text(json.dumps(blocked, indent=2), encoding="utf-8")
        v2 = validate_model_evidence(p_blk)
        assert v2["valid"] is True and v2["overallStatus"] == "blocked" and v2["realModelQualified"] is False
        cases += 1

        # 3. Valid unrun record accepted explicitly as unrun
        unrun = copy.deepcopy(blocked)
        unrun["evidenceClass"] = "unrun"
        unrun["overallStatus"] = "unrun"
        for s in unrun["stages"]:
            s["status"] = "unrun"
        p_unrun = tmp / "valid_unrun.json"
        p_unrun.write_text(json.dumps(unrun, indent=2), encoding="utf-8")
        v3 = validate_model_evidence(p_unrun)
        assert v3["valid"] is True and v3["overallStatus"] == "unrun"
        cases += 1

        def must_reject(label: str, doc_or_text):
            nonlocal cases
            out = tmp / f"bad_{label}.json"
            if isinstance(doc_or_text, str):
                out.write_text(doc_or_text, encoding="utf-8")
            else:
                out.write_text(json.dumps(doc_or_text), encoding="utf-8")
            try:
                validate_model_evidence(out)
            except ModelEvidenceError:
                cases += 1
            else:
                raise AssertionError(f"evidence validator unexpectedly accepted: {label}")

        # Negative 1: omitted stage
        d = copy.deepcopy(base)
        d["stages"].pop(2)
        must_reject("omitted_stage", d)

        # Negative 2: wrong stage order
        d = copy.deepcopy(base)
        d["stages"][1], d["stages"][2] = d["stages"][2], d["stages"][1]
        must_reject("out_of_order_stage", d)

        # Negative 3: non-finite NaN / Infinity in JSON metrics
        raw_nan = json.dumps(base).replace("0.25", "NaN", 1)
        must_reject("nan_metric", raw_nan)
        raw_inf = json.dumps(base).replace("0.25", "Infinity", 1)
        must_reject("inf_metric", raw_inf)

        # Negative 4: absent hash/version
        d = copy.deepcopy(base)
        d["source"]["compilerSha256"] = "not-a-hash"
        must_reject("bad_compiler_hash", d)
        d = copy.deepcopy(base)
        d["experiment"]["tolerancePolicyVersion"] = ""
        must_reject("empty_policy_version", d)

        # Negative 5: mock-as-real labels
        d = copy.deepcopy(base)
        d["evidenceClass"] = "real_backend_passed"
        must_reject("mock_as_real_class", d)
        d = copy.deepcopy(base)
        d["realModelQualified"] = True
        must_reject("mock_real_qualified", d)
        d = copy.deepcopy(base)
        d["backendSelected"] = True
        must_reject("mock_backend_selected", d)
        d = copy.deepcopy(base)
        d["overallStatus"] = "passed"
        must_reject("unqualified_passed", d)

        # Negative 6: compilation-only success claiming training stage passed
        d = copy.deepcopy(base)
        d["stages"][3]["metrics"]["compileOnly"] = True
        must_reject("compile_only_training", d)

        # Negative 7: missing Category-C owner blocker
        d = copy.deepcopy(base)
        d["unresolvedOwnerInputs"] = ["C01", "C02"]
        must_reject("missing_owner_blockers", d)

        # Negative 8: fixture_passed stage with no artifacts
        d = copy.deepcopy(base)
        d["stages"][0]["artifacts"] = []
        must_reject("missing_stage_artifacts", d)

        # Negative 9: unrun stage claiming realNumericalPass
        d = copy.deepcopy(unrun)
        d["stages"][2]["metrics"]["realNumericalPass"] = True
        must_reject("unrun_fabricated_numerical_pass", d)

    assert cases > 0
    print("Model evidence schema: valid fixture/blocked/unrun states and negative rejections passed")
    print(f"L001_CASES={cases}")


if __name__ == "__main__":
    main()
