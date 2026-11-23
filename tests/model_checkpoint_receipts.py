#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted opaque checkpoint provenance and reload receipt checks (l001-p10-checkpoint-receipts)."""

import copy
import hashlib
import json
from pathlib import Path
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PREP = ROOT / "benchmarks/model_prep"
sys.path.insert(0, str(PREP))

from checkpoint_validator import (  # noqa: E402
    CheckpointValidationError,
    canonical_json_hash,
    sha256_bytes,
    validate_checkpoint_receipt,
)


def make_valid_receipt(payload_name: str, payload_bytes: bytes) -> dict:
    manifest = [
        {"name": "layer0.W", "dtype": "float64", "shape": [2, 2], "numel": 4},
        {"name": "layer0.b", "dtype": "float64", "shape": [2], "numel": 2},
    ]
    manifest_sha = canonical_json_hash(manifest)
    config_sha = hashlib.sha256(b"fixture-config-v1").hexdigest()
    input_sha = hashlib.sha256(b"fixture-eval-inputs-v1").hexdigest()
    payload_sha = sha256_bytes(payload_bytes)
    pre_preds = [1.25, -0.5, 0.75, 2.0]
    post_preds = [1.25, -0.5, 0.75, 2.0]
    return {
        "version": 1,
        "kind": "checkpoint-provenance-receipt",
        "evidenceClass": "fixture_validation_only",
        "realWeightsQualified": False,
        "experimentId": "exp-p10-fixture-01",
        "modelId": "fixture-linear-2x2",
        "configSha256": config_sha,
        "inputSetSha256": input_sha,
        "backend": {
            "name": "unselected_opaque_fixture_backend",
            "formatVersion": "opaque-fixture-v1",
            "opaquePayload": True,
        },
        "parameterManifest": manifest,
        "parameterManifestSha256": manifest_sha,
        "payload": {
            "filename": payload_name,
            "bytes": len(payload_bytes),
            "sha256": payload_sha,
        },
        "preSave": {
            "experimentId": "exp-p10-fixture-01",
            "modelId": "fixture-linear-2x2",
            "inputSetSha256": input_sha,
            "predictions": pre_preds,
            "predictionsSha256": canonical_json_hash(pre_preds),
        },
        "postReload": {
            "experimentId": "exp-p10-fixture-01",
            "modelId": "fixture-linear-2x2",
            "configSha256": config_sha,
            "inputSetSha256": input_sha,
            "parameterManifestSha256": manifest_sha,
            "payloadSha256": payload_sha,
            "predictions": post_preds,
            "predictionsSha256": canonical_json_hash(post_preds),
        },
        "reloadTolerance": {"maxAbsDiff": 1e-9},
        "scopeNote": "Synthetic opaque checkpoint receipt validation only; does not establish real backend serialization or trained weight reload.",
    }


def main():
    if not __debug__:
        raise SystemExit("model_checkpoint_receipts checks require assertions; Python -O is not permitted")

    cases = 0
    with tempfile.TemporaryDirectory(prefix="l001-p10-ckpt-") as tmp_str:
        tmp = Path(tmp_str)
        payload_name = "weights_opaque.bin"
        payload_bytes = b"OPAQUE-BACKEND-OWNED-FIXTURE-BYTES-\x00\x01\xfe\xff" * 8
        (tmp / payload_name).write_bytes(payload_bytes)

        base = make_valid_receipt(payload_name, payload_bytes)
        valid_path = tmp / "valid_receipt.json"
        valid_path.write_text(json.dumps(base, indent=2), encoding="utf-8")

        # 1. Valid synthetic opaque receipt accepted strictly as fixture validation only
        verdict = validate_checkpoint_receipt(valid_path, tmp)
        assert verdict["valid"] is True
        assert verdict["evidenceClass"] == "fixture_validation_only"
        assert verdict["realWeightsQualified"] is False
        assert verdict["maxPredictionDiff"] == 0.0
        cases += 1

        def must_reject(label: str, receipt_doc: dict, art_dir: Path = tmp):
            nonlocal cases
            p = art_dir / f"bad_{label}.json"
            p.write_text(json.dumps(receipt_doc), encoding="utf-8")
            try:
                validate_checkpoint_receipt(p, art_dir)
            except CheckpointValidationError:
                cases += 1
            else:
                raise AssertionError(f"checkpoint validator unexpectedly accepted attack: {label}")

        # Attack 1: Truncated opaque payload on disk
        trunc_dir = tmp / "trunc"
        trunc_dir.mkdir()
        (trunc_dir / payload_name).write_bytes(payload_bytes[:-4])
        must_reject("truncated_payload", copy.deepcopy(base), trunc_dir)

        # Attack 2: Same-length bit-flipped / tampered payload bytes on disk
        tamp_dir = tmp / "tampered"
        tamp_dir.mkdir()
        flipped = bytearray(payload_bytes)
        flipped[10] ^= 0x80
        (tamp_dir / payload_name).write_bytes(bytes(flipped))
        must_reject("tampered_payload_bytes", copy.deepcopy(base), tamp_dir)

        # Attack 3: Missing payload file on disk
        miss_dir = tmp / "missing"
        miss_dir.mkdir()
        must_reject("missing_payload", copy.deepcopy(base), miss_dir)

        # Attack 4: Stale weights (post-reload prediction drift exceeds tolerance)
        stale = copy.deepcopy(base)
        stale["postReload"]["predictions"] = [1.25, -0.5, 0.75, 2.01]
        stale["postReload"]["predictionsSha256"] = canonical_json_hash(stale["postReload"]["predictions"])
        must_reject("stale_weights_drift", stale)

        # Attack 5: Stale configSha256 on reload
        stale_cfg = copy.deepcopy(base)
        stale_cfg["postReload"]["configSha256"] = "1" * 64
        must_reject("stale_config_hash", stale_cfg)

        # Attack 6: Cross-model weights (different modelId on reload)
        cross_model = copy.deepcopy(base)
        cross_model["postReload"]["modelId"] = "other-model-99"
        must_reject("cross_model_reload", cross_model)

        # Attack 7: Cross-experiment reload
        cross_exp = copy.deepcopy(base)
        cross_exp["postReload"]["experimentId"] = "other-exp-99"
        must_reject("cross_experiment_reload", cross_exp)

        # Attack 8: Changed parameter shape (manifest mutated or inconsistent numel)
        bad_shape = copy.deepcopy(base)
        bad_shape["parameterManifest"][0]["shape"] = [4, 2]
        must_reject("changed_param_shape_numel", bad_shape)

        bad_manifest_link = copy.deepcopy(base)
        bad_manifest_link["postReload"]["parameterManifestSha256"] = "2" * 64
        must_reject("mismatched_reload_manifest", bad_manifest_link)

        # Attack 9: Missing reload evidence
        no_reload = copy.deepcopy(base)
        no_reload.pop("postReload")
        must_reject("missing_reload_evidence", no_reload)

        # Attack 10: Different evaluation input set between save and reload
        diff_inputs = copy.deepcopy(base)
        diff_inputs["postReload"]["inputSetSha256"] = "3" * 64
        must_reject("different_reload_inputs", diff_inputs)

        # Attack 11: Fake realWeightsQualified=true
        fake_real = copy.deepcopy(base)
        fake_real["realWeightsQualified"] = True
        must_reject("fake_real_weights", fake_real)

        # Attack 12: Path traversal in payload filename
        traversal = copy.deepcopy(base)
        traversal["payload"]["filename"] = "../escape.bin"
        must_reject("path_traversal_filename", traversal)

    assert cases > 0
    print("Model checkpoint receipts: opaque provenance binding and corruption/stale/cross-model rejections passed")
    print(f"L001_CASES={cases}")


if __name__ == "__main__":
    main()
