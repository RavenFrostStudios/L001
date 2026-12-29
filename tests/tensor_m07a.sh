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

# 1. Differential matmul forward + backward verification: cpu (oracle) vs simd (debug & release).
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$root/tests/fixtures/tensor_m07a/matmul_diff.l001" \
        -o "$tmp/diff-cpu-$profile" --cc "$cc" --tensor-backend cpu "${flags[@]}"
    "$tmp/l001c" build "$root/tests/fixtures/tensor_m07a/matmul_diff.l001" \
        -o "$tmp/diff-simd-$profile" --cc "$cc" --tensor-backend simd "${flags[@]}"

    # Verify build.json records tensor_backend accurately.
    python3 - "$tmp/diff-cpu-$profile.build.json" "$tmp/diff-simd-$profile.build.json" <<'PY'
import json, sys
cpu_meta = json.load(open(sys.argv[1], encoding="utf-8"))
simd_meta = json.load(open(sys.argv[2], encoding="utf-8"))
assert cpu_meta["tensor_backend"] == "cpu", cpu_meta
assert simd_meta["tensor_backend"] == "simd", simd_meta
assert "-DL001_TENSOR_BACKEND_SIMD" in simd_meta["flags"] or "/DL001_TENSOR_BACKEND_SIMD" in simd_meta["flags"]
PY
    count=$((count + 1))

    "$tmp/diff-cpu-$profile" >"$tmp/cpu-$profile.out"
    "$tmp/diff-simd-$profile" >"$tmp/simd-$profile.out"
    python3 - "$tmp/cpu-$profile.out" "$tmp/simd-$profile.out" <<'PY'
import sys
cpu_lines = open(sys.argv[1], encoding="utf-8").read().strip().splitlines()
simd_lines = open(sys.argv[2], encoding="utf-8").read().strip().splitlines()
assert len(cpu_lines) == 6 and len(simd_lines) == 6, (cpu_lines, simd_lines)
for cl, sl in zip(cpu_lines, simd_lines):
    dt1, vals1 = cl.split(":", 1)
    dt2, vals2 = sl.split(":", 1)
    assert dt1 == dt2
    tol = 1e-11 if dt1 == "f64" else 1e-4
    for v1, v2 in zip(vals1.split(","), vals2.split(",")):
        diff = abs(float(v1) - float(v2))
        assert diff <= tol, (dt1, v1, v2, diff, tol)
PY
    count=$((count + 1))
done

# 2. Verify runtime vtable dispatch trace selects cpu vs simd.
"$tmp/l001c" emit "$root/tests/fixtures/tensor_m07a/matmul_diff.l001" --kind c >"$tmp/matmul_diff.c"
"$cc" -std=c17 -O2 -DL001_TEST_TENSOR_BACKEND_TRACE "$tmp/matmul_diff.c" -lm -o "$tmp/trace-cpu"
"$cc" -std=c17 -O2 -DL001_TENSOR_BACKEND_SIMD -DL001_TEST_TENSOR_BACKEND_TRACE "$tmp/matmul_diff.c" -lm -o "$tmp/trace-simd"
"$tmp/trace-cpu" >/dev/null 2>"$tmp/trace-cpu.err"
"$tmp/trace-simd" >/dev/null 2>"$tmp/trace-simd.err"
[[ "$(<"$tmp/trace-cpu.err")" == "tensor_backend:cpu" ]]
[[ "$(<"$tmp/trace-simd.err")" == "tensor_backend:simd" ]]
count=$((count + 2))

# 3. Run full independent central finite-difference gradient oracle on simd backend.
"$tmp/l001c" build "$root/tests/fixtures/tensor_autodiff/ops_and_grad.l001" \
    -o "$tmp/autodiff-simd" --cc "$cc" --tensor-backend simd --release
"$tmp/autodiff-simd" >"$tmp/autodiff-simd.out"
python3 "$root/tests/tensor_autodiff.py" <"$tmp/autodiff-simd.out" >/dev/null
count=$((count + 1))

# 4. Run full examples/mlp_xor B-MODEL-CPU verifier on simd + cross-backend checkpoint interop!
"$tmp/l001c" build "$root/examples/mlp_xor" -o "$tmp/mlp-cpu" --cc "$cc" --tensor-backend cpu --release
"$tmp/l001c" build "$root/examples/mlp_xor" -o "$tmp/mlp-simd" --cc "$cc" --tensor-backend simd --release
python3 "$root/tests/model_cpu.py" "$tmp/mlp-simd" >/dev/null
count=$((count + 1))

# Cross-backend checkpoint interop: train on simd -> infer on cpu; train on cpu -> infer on simd.
"$tmp/mlp-simd" train "$tmp/ckpt-simd.bin" >"$tmp/train-simd.out"
"$tmp/mlp-cpu" infer "$tmp/ckpt-simd.bin" >"$tmp/infer-simd-on-cpu.out"
"$tmp/mlp-simd" infer "$tmp/ckpt-simd.bin" >"$tmp/infer-simd-on-simd.out"
cmp "$tmp/infer-simd-on-cpu.out" "$tmp/infer-simd-on-simd.out"

"$tmp/mlp-cpu" train "$tmp/ckpt-cpu.bin" >"$tmp/train-cpu.out"
"$tmp/mlp-simd" infer "$tmp/ckpt-cpu.bin" >"$tmp/infer-cpu-on-simd.out"
"$tmp/mlp-cpu" infer "$tmp/ckpt-cpu.bin" >"$tmp/infer-cpu-on-cpu.out"
cmp "$tmp/infer-cpu-on-simd.out" "$tmp/infer-cpu-on-cpu.out"
count=$((count + 2))

# 5. ASan/UBSan leak and UB verification at -O0 and -O2 on simd backend.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined -DL001_TENSOR_BACKEND_SIMD \
            "$tmp/matmul_diff.c" -lm -o "$tmp/simd-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/simd-asan$opt" >/dev/null
        count=$((count + 1))
    done
fi

# 6. Incremental cache invalidation when switching tensor backends.
proj="$tmp/inc_mlp"
cp -R "$root/examples/mlp_xor" "$proj"
"$tmp/l001c" build "$proj" -o "$tmp/inc-out" --cc "$cc" --incremental --tensor-backend cpu --dump-invalidation >"$tmp/inv1.json"
"$tmp/l001c" build "$proj" -o "$tmp/inc-out" --cc "$cc" --incremental --tensor-backend simd --dump-invalidation >"$tmp/inv2.json"
python3 - "$tmp/inv1.json" "$tmp/inv2.json" <<'PY'
import json, sys
r1 = json.load(open(sys.argv[1], encoding="utf-8"))
r2 = json.load(open(sys.argv[2], encoding="utf-8"))
assert r2["cache_hit"] is False, r2
assert r1["cache_key"] != r2["cache_key"], (r1, r2)
PY
count=$((count + 1))

# 7. Negative CLI check: invalid --tensor-backend rejected with status 2.
status=0
"$tmp/l001c" build "$root/tests/fixtures/tensor_m07a/matmul_diff.l001" \
    -o "$tmp/bad-backend" --cc "$cc" --tensor-backend bogus >"$tmp/bad.out" 2>"$tmp/bad.err" || status=$?
[[ "$status" -eq 2 ]]
rg -Fq -- "--tensor-backend requires cpu, simd, blas, or cuda" "$tmp/bad.err"
count=$((count + 1))

# 8. Formatter check on fixture.
"$tmp/l001c" fmt "$root/tests/fixtures/tensor_m07a/matmul_diff.l001" --check
count=$((count + 1))

echo 'M07a Tensor backend vtable, CPU vs SIMD differential matmul/autodiff, cross-backend checkpoint interop, sanitizer, and CLI checks passed'
echo "L001_CASES=$count"
