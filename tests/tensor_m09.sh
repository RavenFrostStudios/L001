#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cc="${L001_TEST_CC:-gcc}"
count=0

bash "$root/tests/build_compiler.sh" "$tmp/l001c"

# 1. Central finite-difference oracle for reshape, slice_cols, concat_cols on cpu and simd backends.
for backend in cpu simd; do
    "$tmp/l001c" build "$root/tests/fixtures/tensor_m09/shape_ops_and_grad.l001" \
        -o "$tmp/shape-$backend" --cc "$cc" --tensor-backend "$backend" --release
    "$tmp/shape-$backend" >"$tmp/shape-$backend.out"
    python3 "$root/tests/tensor_m09.py" <"$tmp/shape-$backend.out" >/dev/null
    count=$((count + 1))
done

# 2. Pure-L001 multi-head Transformer cross-backend JSON checkpoint round-trip (cpu <-> simd)
#    plus L001_CKPT_DIR (std.env.get + std.path.join) and independent Python JSON schema inspection.
"$tmp/l001c" build "$root/examples/tiny_transformer" -o "$tmp/tr-cpu" --cc "$cc" --tensor-backend cpu --release
"$tmp/l001c" build "$root/examples/tiny_transformer" -o "$tmp/tr-simd" --cc "$cc" --tensor-backend simd --release

ckpt_dir="$tmp/ckpts"
mkdir -p "$ckpt_dir"

"$tmp/tr-cpu" train "$ckpt_dir/from_cpu.json" >"$tmp/train-cpu.out"
"$tmp/tr-simd" infer "$ckpt_dir/from_cpu.json" >"$tmp/infer-cpu-on-simd.out"

L001_CKPT_DIR="$ckpt_dir" "$tmp/tr-simd" train "from_simd.json" >"$tmp/train-simd.out"
L001_CKPT_DIR="$ckpt_dir" "$tmp/tr-cpu" infer "from_simd.json" >"$tmp/infer-simd-on-cpu.out"

python3 - "$ckpt_dir/from_cpu.json" "$ckpt_dir/from_simd.json" \
    "$tmp/train-cpu.out" "$tmp/infer-cpu-on-simd.out" \
    "$tmp/train-simd.out" "$tmp/infer-simd-on-cpu.out" <<'PY'
import json, math, sys

def parse_kv(path):
    d = {}
    for line in open(path, encoding="utf-8").read().strip().splitlines():
        k, v = line.split("=", 1)
        d[k] = v
    return d

expected_shapes = {
    "tok_emb": 64, "pos_emb": 48, "ln1_g": 8, "ln1_b": 8,
    "wq": 64, "wk": 64, "wv": 64, "wo": 64,
    "ln2_g": 8, "ln2_b": 8, "w1": 128, "b1": 16,
    "w2": 128, "b2": 8, "lnf_g": 8, "lnf_b": 8,
    "w_head": 64, "b_head": 8,
}
for ckpt_path in sys.argv[1:3]:
    doc = json.load(open(ckpt_path, encoding="utf-8"))
    assert doc["format"] == "l001-transformer-v1", doc.get("format")
    assert doc["n_heads"] == 2, doc.get("n_heads")
    for k, n in expected_shapes.items():
        arr = doc[k]
        assert isinstance(arr, list) and len(arr) == n, (k, len(arr), n)
        assert all(isinstance(x, (int, float)) and math.isfinite(x) for x in arr), k

tr_cpu, inf_simd, tr_simd, inf_cpu = [parse_kv(p) for p in sys.argv[3:7]]
for name, d in [("tr_cpu", tr_cpu), ("inf_simd", inf_simd), ("tr_simd", tr_simd), ("inf_cpu", inf_cpu)]:
    assert int(d["CORRECT"]) == 6 and int(d["TOTAL"]) == 6, (name, d)

for label, a_kv, b_kv in [("cpu->simd", tr_cpu, inf_simd), ("simd->cpu", tr_simd, inf_cpu)]:
    la = [float(x) for x in a_kv["LOGITS"].split(",")]
    lb = [float(x) for x in b_kv["LOGITS"].split(",")]
    assert len(la) == 48 and len(lb) == 48
    for x, y in zip(la, lb):
        assert abs(x - y) <= 1e-10, (label, x, y, abs(x - y))
PY
count=$((count + 3))

# 3. Corrupt / truncated JSON checkpoint rejected cleanly (non-zero exit).
printf '{"format":"l001-transformer-v1","n_heads":2,"tok_emb":[1.0]}' >"$ckpt_dir/bad.json"
status=0
"$tmp/tr-cpu" infer "$ckpt_dir/bad.json" >"$tmp/bad.out" 2>"$tmp/bad.err" || status=$?
[[ "$status" -eq 1 ]]
rg -Fq "weight_length_mismatch" "$tmp/bad.err"
count=$((count + 1))

# Change only the architecture metadata of a complete, usable checkpoint.
python3 - "$ckpt_dir" <<'PYTHON'
import json
import sys
from pathlib import Path

directory = Path(sys.argv[1])
weights = json.loads((directory / "from_cpu.json").read_text())
for name, heads in (("wrong", 1), ("text", "2"), ("missing", None)):
    doc = dict(weights, n_heads=heads)
    if heads is None:
        del doc["n_heads"]
    (directory / (name + ".json")).write_text(json.dumps(doc))
PYTHON
for variant in wrong text missing; do
    status=0
    "$tmp/tr-cpu" infer "$ckpt_dir/$variant.json" >"$tmp/bad.out" 2>"$tmp/bad.err" || status=$?
    [[ "$status" -eq 1 ]]
    expected=incompatible_n_heads
    if [[ "$variant" == missing ]]; then expected=missing_n_heads; fi
    rg -Fxq "$expected" "$tmp/bad.err"
    count=$((count + 1))
done

# 4. ASan/UBSan leak and UB checks at -O0 and -O2 on shape_ops_and_grad and tiny_transformer train+infer.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/tensor_m09/shape_ops_and_grad.l001" --kind c >"$tmp/shape.c"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined -DL001_TENSOR_BACKEND_SIMD \
            "$tmp/shape.c" -lm -o "$tmp/shape-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/shape-asan$opt" >/dev/null
        count=$((count + 1))
    done

    units="$tmp/tr-simd.units"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined -DL001_TENSOR_BACKEND_SIMD \
            -I"$units" "$tmp/tr-simd.c" "$units"/l001_unit_*.c -lm -o "$tmp/tr-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/tr-asan$opt" train "$ckpt_dir/asan$opt.json" >/dev/null
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/tr-asan$opt" infer "$ckpt_dir/asan$opt.json" >/dev/null
        count=$((count + 1))
    done
fi

# 5. Formatter checks on all M09 L001 sources.
"$tmp/l001c" fmt "$root/tests/fixtures/tensor_m09/shape_ops_and_grad.l001" --check
"$tmp/l001c" fmt "$root/examples/tiny_transformer/src/layers.l001" --check
"$tmp/l001c" fmt "$root/examples/tiny_transformer/src/ckpt.l001" --check
"$tmp/l001c" fmt "$root/examples/tiny_transformer/src/main.l001" --check
count=$((count + 4))

echo 'M09 differentiable reshape/slice_cols/concat_cols, 2-head causal attention, pure-L001 JSON checkpoint round-trip (cpu<->simd), sanitizer, and formatter checks passed'
echo "L001_CASES=$count"
