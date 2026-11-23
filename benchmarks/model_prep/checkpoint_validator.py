#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Backend-neutral opaque checkpoint provenance and reload validator (l001-p10-checkpoint-receipts).

Treats checkpoint payload bytes strictly as opaque, versioned backend-owned data.
Performs zero deserialization (no pickle, no native object loading, no code execution).
Verifies payload existence, exact byte length & SHA-256, parameter manifest integrity,
model/experiment/config/input provenance binding, and pre-save vs post-reload
prediction agreement within declared tolerance.
"""

import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SCHEMA_PATH = Path(__file__).resolve().parent / "schemas/checkpoint-receipt-v1.json"
MAX_ALLOWED_RELOAD_TOL = 1e-4


class CheckpointValidationError(ValueError):
    """Raised when a checkpoint receipt or opaque payload fails validation."""


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def canonical_json_hash(obj) -> str:
    return hashlib.sha256(json.dumps(obj, sort_keys=True, separators=(",", ":")).encode("utf-8")).hexdigest()


def _reject_nonfinite(token: str):
    raise CheckpointValidationError(f"non-finite numeric constant rejected: {token!r}")


def _validate_predictions(values, label: str) -> list[float]:
    if not isinstance(values, list) or not values:
        raise CheckpointValidationError(f"{label} predictions must be a non-empty list")
    out: list[float] = []
    for idx, val in enumerate(values):
        if isinstance(val, bool) or not isinstance(val, (int, float)) or not math.isfinite(val):
            raise CheckpointValidationError(f"{label} prediction[{idx}] is non-finite or non-numeric: {val!r}")
        out.append(float(val))
    return out


def validate_checkpoint_receipt(receipt_path: Path, artifact_dir: Path) -> dict:
    """Strictly validate a checkpoint provenance receipt and its opaque payload on disk."""
    if not receipt_path.is_file():
        raise CheckpointValidationError(f"checkpoint receipt missing: {receipt_path}")

    try:
        doc = json.loads(receipt_path.read_text(encoding="utf-8"), parse_constant=_reject_nonfinite)
    except json.JSONDecodeError as exc:
        raise CheckpointValidationError(f"invalid JSON in checkpoint receipt: {exc}") from exc

    if doc.get("realWeightsQualified") is not False:
        raise CheckpointValidationError("fixture checkpoint validator cannot certify realWeightsQualified=true")
    if doc.get("evidenceClass") != "fixture_validation_only":
        raise CheckpointValidationError(f"unauthorized evidenceClass: {doc.get('evidenceClass')!r}")

    proc = subprocess.run(
        [sys.executable, str(ROOT / "tests/validate_diagnostics.py"), str(SCHEMA_PATH), str(receipt_path)],
        capture_output=True,
        text=True,
        timeout=15,
    )
    if proc.returncode != 0:
        raise CheckpointValidationError(f"checkpoint receipt schema failure: {proc.stderr.strip()}")

    # 1. Validate parameter manifest and numel == prod(shape)
    manifest = doc["parameterManifest"]
    if not manifest:
        raise CheckpointValidationError("parameterManifest must not be empty")
    seen_names = set()
    for param in manifest:
        name = param["name"]
        if name in seen_names:
            raise CheckpointValidationError(f"duplicate parameter name in manifest: {name!r}")
        seen_names.add(name)
        shape = param["shape"]
        if not shape:
            raise CheckpointValidationError(f"parameter {name!r} has empty shape")
        prod = 1
        for dim in shape:
            prod *= dim
        if prod != param["numel"]:
            raise CheckpointValidationError(
                f"parameter {name!r} numel {param['numel']} != product(shape) {prod}"
            )
    if doc["parameterManifestSha256"] != canonical_json_hash(manifest):
        raise CheckpointValidationError("parameterManifestSha256 does not match parameterManifest contents")

    # 2. Validate opaque payload file on disk (strictly read raw bytes, never deserialize)
    payload_info = doc["payload"]
    filename = payload_info["filename"]
    if "/" in filename or "\\" in filename or filename in (".", ".."):
        raise CheckpointValidationError(f"unsafe payload filename: {filename!r}")
    payload_path = (artifact_dir / filename).resolve()
    if not payload_path.is_relative_to(artifact_dir.resolve()):
        raise CheckpointValidationError("payload path escapes artifact directory")
    if not payload_path.is_file() or payload_path.is_symlink():
        raise CheckpointValidationError(f"opaque checkpoint payload missing or symlink: {payload_path}")
    actual_bytes = payload_path.stat().st_size
    if actual_bytes != payload_info["bytes"]:
        raise CheckpointValidationError(
            f"checkpoint payload byte length {actual_bytes} != recorded {payload_info['bytes']}"
        )
    actual_sha = sha256_file(payload_path)
    if actual_sha != payload_info["sha256"]:
        raise CheckpointValidationError("checkpoint payload SHA-256 mismatch (corrupted or tampered bytes)")

    # 3. Validate reload tolerance bounds
    tol = doc["reloadTolerance"]["maxAbsDiff"]
    if isinstance(tol, bool) or not isinstance(tol, (int, float)) or not math.isfinite(tol):
        raise CheckpointValidationError(f"invalid reloadTolerance.maxAbsDiff: {tol!r}")
    if tol < 0.0 or tol > MAX_ALLOWED_RELOAD_TOL:
        raise CheckpointValidationError(f"reloadTolerance.maxAbsDiff={tol} out of range [0, {MAX_ALLOWED_RELOAD_TOL}]")

    # 4. Bind preSave and postReload provenance to the exact same experiment, model, config, manifest, input set & payload
    pre = doc["preSave"]
    post = doc["postReload"]
    if pre["experimentId"] != doc["experimentId"] or post["experimentId"] != doc["experimentId"]:
        raise CheckpointValidationError("experimentId mismatch across checkpoint save/reload provenance")
    if pre["modelId"] != doc["modelId"] or post["modelId"] != doc["modelId"]:
        raise CheckpointValidationError("cross-model checkpoint reload rejected (modelId mismatch)")
    if post["configSha256"] != doc["configSha256"]:
        raise CheckpointValidationError("postReload configSha256 differs from experiment configSha256")
    if pre["inputSetSha256"] != doc["inputSetSha256"] or post["inputSetSha256"] != doc["inputSetSha256"]:
        raise CheckpointValidationError("preSave/postReload inputSetSha256 mismatch")
    if post["parameterManifestSha256"] != doc["parameterManifestSha256"]:
        raise CheckpointValidationError("postReload parameterManifestSha256 differs from saved manifest")
    if post["payloadSha256"] != actual_sha:
        raise CheckpointValidationError("postReload payloadSha256 differs from validated payload SHA-256")

    pre_preds = _validate_predictions(pre["predictions"], "preSave")
    post_preds = _validate_predictions(post["predictions"], "postReload")
    if pre["predictionsSha256"] != canonical_json_hash(pre["predictions"]):
        raise CheckpointValidationError("preSave predictionsSha256 mismatch")
    if post["predictionsSha256"] != canonical_json_hash(post["predictions"]):
        raise CheckpointValidationError("postReload predictionsSha256 mismatch")
    if len(pre_preds) != len(post_preds):
        raise CheckpointValidationError(
            f"prediction length mismatch: preSave={len(pre_preds)} vs postReload={len(post_preds)}"
        )

    max_diff = 0.0
    for idx, (a, b) in enumerate(zip(pre_preds, post_preds)):
        diff = abs(a - b)
        max_diff = max(max_diff, diff)
        if diff > tol:
            raise CheckpointValidationError(
                f"stale/divergent weights at prediction[{idx}]: preSave={a}, postReload={b}, diff={diff} > tol={tol}"
            )

    return {
        "valid": True,
        "evidenceClass": "fixture_validation_only",
        "realWeightsQualified": False,
        "payloadSha256": actual_sha,
        "payloadBytes": actual_bytes,
        "parameterCount": len(manifest),
        "maxPredictionDiff": max_diff,
    }
