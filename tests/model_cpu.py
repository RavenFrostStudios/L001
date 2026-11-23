#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Independent Python B-MODEL-CPU verifier for examples/mlp_xor (M04-M06)."""

import hashlib
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile


EVAL_INPUTS = [
    -0.9, -1.1, -2.0, 0.2,
    -1.1, -0.9, -2.0, -0.2,
    0.9, 1.1, 2.0, -0.2,
    1.1, 0.9, 2.0, 0.2,
    -0.9, 1.1, 0.2, -2.0,
    -1.1, 0.9, -0.2, -2.0,
    0.9, -1.1, -0.2, 2.0,
    1.1, -0.9, 0.2, 2.0,
]
EVAL_LABELS = [0, 0, 0, 0, 1, 1, 1, 1]


def parse_kv(text: str) -> dict[str, str]:
    result: dict[str, str] = {}
    for line in text.strip().splitlines():
        k, v = line.split("=", 1)
        result[k] = v
    return result


def parse_floats(raw: str) -> list[float]:
    return [float(x) for x in raw.split(",")]


def decode_checkpoint(path: str) -> tuple[str, dict[str, tuple[int, int, int, list[float]]]]:
    data = open(path, "rb").read()
    assert len(data) >= 48, "checkpoint too short"
    body, digest = data[:-32], data[-32:]
    actual = hashlib.sha256(body).digest()
    assert actual == digest, "SHA-256 mismatch in binary checkpoint"
    assert body[:8] == b"L001CKPT", f"unexpected magic: {body[:8]!r}"
    version, count = struct.unpack_from("<II", body, 8)
    assert version == 1, f"unexpected version: {version}"
    assert count == 4, f"unexpected param count: {count}"
    pos = 16
    params: dict[str, tuple[int, int, int, list[float]]] = {}
    for _ in range(count):
        (nlen,) = struct.unpack_from("<I", body, pos)
        pos += 4
        name = body[pos : pos + nlen].decode("utf-8")
        pos += nlen
        dtype = body[pos]
        pos += 1
        rows, cols = struct.unpack_from("<II", body, pos)
        pos += 8
        n = rows * cols
        if dtype == 0:
            vals = list(struct.unpack_from(f"<{n}d", body, pos))
            pos += n * 8
        elif dtype == 1:
            vals = list(struct.unpack_from(f"<{n}f", body, pos))
            pos += n * 4
        else:
            raise AssertionError(f"bad dtype: {dtype}")
        params[name] = (dtype, rows, cols, vals)
    assert pos == len(body), "trailing bytes in checkpoint body"
    return digest.hex(), params


def python_mlp_forward(params: dict[str, tuple[int, int, int, list[float]]]) -> list[float]:
    w1 = params["w1"][3]
    b1 = params["b1"][3]
    w2 = params["w2"][3]
    b2 = params["b2"][3]
    out: list[float] = []
    for r in range(8):
        x = EVAL_INPUTS[r * 4 : (r + 1) * 4]
        h = []
        for j in range(8):
            s = b1[j] + sum(x[k] * w1[k * 8 + j] for k in range(4))
            h.append(math.tanh(s))
        for c in range(2):
            out.append(b2[c] + sum(h[j] * w2[j * 2 + c] for j in range(8)))
    return out


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: model_cpu.py <mlp_xor_binary>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    cases = 0

    with tempfile.TemporaryDirectory() as tmp:
        ckpt_f64 = os.path.join(tmp, "mlp_f64.l001ckpt")
        train = subprocess.run([binary, "train", ckpt_f64], capture_output=True, text=True, check=True)
        tr = parse_kv(train.stdout)
        init_loss = float(tr["INIT_LOSS"])
        final_loss = float(tr["FINAL_LOSS"])
        heldout_correct = int(tr["HELDOUT_CORRECT"])
        pre_logits = parse_floats(tr["PRE_LOGITS"])
        ckpt_hex = tr["CKPT_SHA256"]

        # 1. Nontrivial learning & held-out accuracy
        assert tr["DTYPE"] == "F64"
        assert math.isfinite(init_loss) and math.isfinite(final_loss)
        assert final_loss < init_loss * 0.1, f"loss did not drop 10x: {init_loss} -> {final_loss}"
        assert heldout_correct == 8, f"expected 8/8 heldout accuracy, got {heldout_correct}"
        cases += 1

        # 2. Independent binary checkpoint parse + SHA-256 + independent Python forward pass
        parsed_hex, params = decode_checkpoint(ckpt_f64)
        assert parsed_hex == ckpt_hex, "L001 SHA-256 differs from Python hashlib.sha256"
        assert params["w1"][:3] == (0, 4, 8)
        assert params["b1"][:3] == (0, 1, 8)
        assert params["w2"][:3] == (0, 8, 2)
        assert params["b2"][:3] == (0, 1, 2)
        ref_logits = python_mlp_forward(params)
        for a, e in zip(pre_logits, ref_logits):
            assert abs(a - e) <= 1e-12 + 1e-12 * abs(e), f"pre_logit mismatch {a} vs {e}"
        cases += 1

        # 3. Clean zero-Python deployment directory reload & bit-exact agreement
        deploy_dir = os.path.join(tmp, "deploy")
        os.makedirs(deploy_dir)
        deploy_bin = os.path.join(deploy_dir, "mlp_xor")
        deploy_ckpt = os.path.join(deploy_dir, "weights.l001ckpt")
        shutil.copy2(binary, deploy_bin)
        shutil.copy2(ckpt_f64, deploy_ckpt)
        clean_env = {"PATH": "/usr/bin:/bin", "LC_ALL": "C"}
        infer = subprocess.run(
            [deploy_bin, "infer", deploy_ckpt],
            cwd=deploy_dir,
            env=clean_env,
            capture_output=True,
            text=True,
            check=True,
        )
        inf = parse_kv(infer.stdout)
        assert int(inf["POST_CORRECT"]) == 8
        post_logits = parse_floats(inf["POST_LOGITS"])
        max_diff = max(abs(a - b) for a, b in zip(pre_logits, post_logits))
        assert max_diff == 0.0, f"expected bit-exact F64 reload, got max_diff={max_diff}"
        cases += 1

        # 4. Five negative checkpoint corruption checks (must all fail closed)
        raw = open(ckpt_f64, "rb").read()
        body = raw[:-32]

        # 4a. Bad magic (with valid SHA-256 over mutated body so magic check itself triggers!)
        bad_magic_body = b"BADMAGIC" + body[8:]
        bad_magic = os.path.join(tmp, "bad_magic.ckpt")
        open(bad_magic, "wb").write(bad_magic_body + hashlib.sha256(bad_magic_body).digest())
        r = subprocess.run([deploy_bin, "infer", bad_magic], capture_output=True, text=True)
        assert r.returncode != 0 and "bad checkpoint magic" in r.stderr
        cases += 1

        # 4b. Unsupported version (version=2 with valid SHA-256)
        bad_ver_body = body[:8] + struct.pack("<I", 2) + body[12:]
        bad_ver = os.path.join(tmp, "bad_ver.ckpt")
        open(bad_ver, "wb").write(bad_ver_body + hashlib.sha256(bad_ver_body).digest())
        r = subprocess.run([deploy_bin, "infer", bad_ver], capture_output=True, text=True)
        assert r.returncode != 0 and "unsupported checkpoint version" in r.stderr
        cases += 1

        # 4c. Truncated file
        trunc = os.path.join(tmp, "trunc.ckpt")
        open(trunc, "wb").write(raw[:30])
        r = subprocess.run([deploy_bin, "infer", trunc], capture_output=True, text=True)
        assert r.returncode != 0 and "truncated" in r.stderr
        cases += 1

        # 4d. Flipped byte in weight payload (SHA-256 mismatch)
        flipped = bytearray(raw)
        flipped[40] ^= 0x01
        bad_hash = os.path.join(tmp, "bad_hash.ckpt")
        open(bad_hash, "wb").write(bytes(flipped))
        r = subprocess.run([deploy_bin, "infer", bad_hash], capture_output=True, text=True)
        assert r.returncode != 0 and "SHA-256 mismatch" in r.stderr
        cases += 1

        # 4e. Wrong tensor shape / cross-model checkpoint (valid SHA-256 over cols=7 instead of 8)
        # w1 header: pos 16..20 nlen=2, 20..22 "w1", 22 dtype=0, 23..27 rows=4, 27..31 cols=8
        bad_shape_body = body[:27] + struct.pack("<I", 7) + body[31:]
        bad_shape = os.path.join(tmp, "bad_shape.ckpt")
        open(bad_shape, "wb").write(bad_shape_body + hashlib.sha256(bad_shape_body).digest())
        r = subprocess.run([deploy_bin, "infer", bad_shape], capture_output=True, text=True)
        assert r.returncode != 0 and "schema/shape mismatch" in r.stderr
        cases += 1

        # 5. F32 smoke: training convergence + bit-exact checkpoint reload + rejecting F32 ckpt in F64 infer
        ckpt_f32 = os.path.join(tmp, "mlp_f32.l001ckpt")
        smoke = subprocess.run([binary, "smoke_f32", ckpt_f32], capture_output=True, text=True, check=True)
        sm = parse_kv(smoke.stdout)
        assert sm["DTYPE"] == "F32"
        assert float(sm["FINAL_LOSS"]) < float(sm["INIT_LOSS"]) * 0.1
        assert int(sm["PRE_CORRECT"]) == 8 and int(sm["POST_CORRECT"]) == 8
        f32_pre = parse_floats(sm["PRE_LOGITS"])
        f32_post = parse_floats(sm["POST_LOGITS"])
        assert max(abs(a - b) for a, b in zip(f32_pre, f32_post)) == 0.0
        # Cross-dtype rejection: loading F32 checkpoint via F64 `infer` must fail closed!
        r = subprocess.run([deploy_bin, "infer", ckpt_f32], capture_output=True, text=True)
        assert r.returncode != 0 and "schema/shape mismatch" in r.stderr
        cases += 2

    print(f"MODEL_CPU_CASES={cases}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
