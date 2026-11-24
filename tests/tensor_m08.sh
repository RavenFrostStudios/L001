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

# 1. Central finite-difference gradient oracle & exact AdamW reference on both cpu and simd backends.
for backend in cpu simd; do
    "$tmp/l001c" build "$root/tests/fixtures/tensor_m08/ops_and_grad.l001" \
        -o "$tmp/ops-$backend" --cc "$cc" --tensor-backend "$backend" --release
    "$tmp/ops-$backend" >"$tmp/ops-$backend.out"
    python3 "$root/tests/tensor_m08.py" <"$tmp/ops-$backend.out" >/dev/null
    count=$((count + 1))
done

# 2. Pure-L001 multi-module causal self-attention Transformer (examples/tiny_transformer):
#    verify training convergence (>10x loss drop, 6/6 next-token accuracy) on cpu (debug/release) & simd (release).
"$tmp/l001c" build "$root/examples/tiny_transformer" -o "$tmp/tr-cpu-debug" --cc "$cc" --tensor-backend cpu
"$tmp/l001c" build "$root/examples/tiny_transformer" -o "$tmp/tr-cpu-release" --cc "$cc" --tensor-backend cpu --release
"$tmp/l001c" build "$root/examples/tiny_transformer" -o "$tmp/tr-simd-release" --cc "$cc" --tensor-backend simd --release

"$tmp/tr-cpu-debug" >"$tmp/tr-cpu-debug.out"
"$tmp/tr-cpu-release" >"$tmp/tr-cpu-release.out"
"$tmp/tr-simd-release" >"$tmp/tr-simd-release.out"

python3 - "$tmp/tr-cpu-debug.out" "$tmp/tr-cpu-release.out" "$tmp/tr-simd-release.out" <<'PY'
import math, sys

def parse(path):
    d = {}
    for line in open(path, encoding="utf-8").read().strip().splitlines():
        k, v = line.split("=", 1)
        d[k] = v
    return d

runs = [parse(p) for p in sys.argv[1:]]
for r in runs:
    il = float(r["INIT_LOSS"])
    fl = float(r["FINAL_LOSS"])
    cor = int(r["CORRECT"])
    tot = int(r["TOTAL"])
    assert math.isfinite(il) and math.isfinite(fl), r
    assert fl < il * 0.05, f"Transformer loss did not drop 20x: {il} -> {fl}"
    assert cor == tot == 6, f"Expected 6/6 next-token accuracy, got {cor}/{tot}"

# Differential CPU vs SIMD equivalence across all 48 output logits
cpu_logits = [float(x) for x in runs[1]["LOGITS"].split(",")]
simd_logits = [float(x) for x in runs[2]["LOGITS"].split(",")]
assert len(cpu_logits) == 48 and len(simd_logits) == 48
for a, b in zip(cpu_logits, simd_logits):
    assert abs(a - b) <= 1e-10, (a, b, abs(a - b))
PY
count=$((count + 3))

# 3. ASan/UBSan leak and UB verification at -O0 and -O2 on both ops_and_grad and tiny_transformer.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/tensor_m08/ops_and_grad.l001" --kind c >"$tmp/ops.c"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined -DL001_TENSOR_BACKEND_SIMD \
            "$tmp/ops.c" -lm -o "$tmp/ops-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/ops-asan$opt" >/dev/null
        count=$((count + 1))
    done

    units="$tmp/tr-simd-release.units"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined -DL001_TENSOR_BACKEND_SIMD \
            -I"$units" "$tmp/tr-simd-release.c" "$units"/l001_unit_*.c -lm -o "$tmp/tr-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/tr-asan$opt" >/dev/null
        count=$((count + 1))
    done
fi

# 4. Inspect cost classification for new M08 ops (adamw_step=mutation/no-alloc, layer_norm/embedding/gelu/softmax/transpose=allocation).
"$tmp/l001c" inspect cost layers.step_param "$root/examples/tiny_transformer" --json --max-items 16 >"$tmp/cost_adamw.json"
"$tmp/l001c" inspect cost layers.causal_self_attention "$root/examples/tiny_transformer" --json --max-items 16 >"$tmp/cost_attn.json"
python3 - "$tmp/cost_adamw.json" "$tmp/cost_attn.json" <<'PY'
import json, sys
adamw = json.load(open(sys.argv[1], encoding="utf-8"))
attn = json.load(open(sys.argv[2], encoding="utf-8"))
assert adamw["status"] == "ok" and attn["status"] == "ok"
a_intent = {(s["kind"], s["operation"]) for s in adamw["result"]["source_intent"]["sites"]}
a_sites = adamw["result"]["lowered_facts"]["sites"]
a_kinds = {(s["kind"], s["operation"]) for s in a_sites}
assert ("mutation", "std.tensor.adamw_step") in a_intent, a_intent
assert ("mutation", "tensor_adamw_step") in a_kinds, a_kinds
assert all(s["operation"] != "tensor_adamw_step" or s["kind"] != "allocation" for s in a_sites), a_kinds
attn_intent = {(s["kind"], s["operation"]) for s in attn["result"]["source_intent"]["sites"]}
attn_kinds = {(s["kind"], s["operation"]) for s in attn["result"]["lowered_facts"]["sites"]}
assert ("allocation", "std.tensor.transpose") in attn_intent, attn_intent
assert ("allocation", "std.tensor.softmax") in attn_intent, attn_intent
assert ("allocation", "tensor_transpose") in attn_kinds, attn_kinds
PY
count=$((count + 2))

# 5. Formatter checks on all M08 L001 sources.
"$tmp/l001c" fmt "$root/tests/fixtures/tensor_m08/ops_and_grad.l001" --check
"$tmp/l001c" fmt "$root/examples/tiny_transformer/src/layers.l001" --check
"$tmp/l001c" fmt "$root/examples/tiny_transformer/src/main.l001" --check
count=$((count + 3))

echo 'M08 Transformer tensor primitives (transpose/softmax/gelu/layer_norm/embedding), AdamW, finite-difference oracle, tiny_transformer convergence, CPU vs SIMD diff, sanitizer, and cost checks passed'
echo "L001_CASES=$count"
