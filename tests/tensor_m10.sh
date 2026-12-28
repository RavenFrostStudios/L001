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

# 1. Exact grad_norm & clip_grad_norm verification (F64 & F32 + negative checks) in debug & release.
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$root/tests/fixtures/tensor_m10/grad_clip.l001" \
        -o "$tmp/grad_clip-$profile" --cc "$cc" "${flags[@]}"
    "$tmp/grad_clip-$profile" >"$tmp/grad_clip-$profile.out"
    python3 "$root/tests/tensor_m10.py" <"$tmp/grad_clip-$profile.out" >/dev/null
    count=$((count + 1))
done

# 2. Pure-L001 text tokenizer + gradient-clipped Transformer training + prompt generation on cpu & simd.
"$tmp/l001c" build "$root/examples/tiny_transformer" -o "$tmp/tr-cpu" --cc "$cc" --tensor-backend cpu --release
"$tmp/l001c" build "$root/examples/tiny_transformer" -o "$tmp/tr-simd" --cc "$cc" --tensor-backend simd --release

"$tmp/tr-cpu" train "$tmp/ckpt-cpu.json" >"$tmp/train-cpu.out"
"$tmp/tr-simd" train "$tmp/ckpt-simd.json" >"$tmp/train-simd.out"

# Context-dependent disambiguation:
#   "  the  " -> "cat" (id 2)
#   "the   cat   the" -> "mat" (id 4)
#   "the cat the mat and took" -> "nap" (id 7)
for backend in cpu simd; do
    bin="$tmp/tr-$backend"
    ckpt="$tmp/ckpt-$backend.json"
    out1="$("$bin" generate "$ckpt" "  the  ")"
    out2="$("$bin" generate "$ckpt" "the   cat   the")"
    out3="$("$bin" generate "$ckpt" "the cat the mat and took")"
    python3 - "$out1" "$out2" "$out3" <<'PY'
import sys
def parse(s):
    return dict(line.split("=", 1) for line in s.strip().splitlines())
r1, r2, r3 = parse(sys.argv[1]), parse(sys.argv[2]), parse(sys.argv[3])
assert r1["NEXT_TOKEN"] == "cat" and r1["NEXT_ID"] == "2", r1
assert r2["NEXT_TOKEN"] == "mat" and r2["NEXT_ID"] == "4", r2
assert r3["NEXT_TOKEN"] == "nap" and r3["NEXT_ID"] == "7", r3
PY
    count=$((count + 1))
done

# Reject empty prompt cleanly
status=0
"$tmp/tr-cpu" generate "$tmp/ckpt-cpu.json" "   " >"$tmp/badp.out" 2>"$tmp/badp.err" || status=$?
[[ "$status" -eq 1 ]]
rg -Fq "empty_prompt" "$tmp/badp.err"
count=$((count + 1))

# The Android adapter shares this model and uses the same frozen CPU checkpoint.
bridge_cases="$(bash "$root/examples/android_token_demo/host-test.sh" \
    "$tmp/l001c" "$tmp/tr-cpu" "$tmp/ckpt-cpu.json" "$tmp/android-bridge")"
[[ "$bridge_cases" =~ ^BRIDGE_CASES=([1-9][0-9]*)$ ]]
count=$((count + BASH_REMATCH[1]))

# 3. Inspect cost classification: grad_norm zero-alloc/zero-mutation; clip_grad_norm mutation/zero-alloc.
"$tmp/l001c" inspect cost grad_clip.cost_grad_norm_only \
    "$root/tests/fixtures/tensor_m10/grad_clip.l001" --json --max-items 16 >"$tmp/cost_gn.json"
"$tmp/l001c" inspect cost grad_clip.cost_clip_only \
    "$root/tests/fixtures/tensor_m10/grad_clip.l001" --json --max-items 16 >"$tmp/cost_clip.json"
python3 - "$tmp/cost_gn.json" "$tmp/cost_clip.json" <<'PY'
import json, sys
gn = json.load(open(sys.argv[1], encoding="utf-8"))
cl = json.load(open(sys.argv[2], encoding="utf-8"))
assert gn["status"] == "ok" and cl["status"] == "ok"
assert all(s["kind"] not in ("allocation", "mutation") for s in gn["result"]["lowered_facts"]["sites"]), gn
cl_sites = {(s["kind"], s["operation"]) for s in cl["result"]["lowered_facts"]["sites"]}
assert ("mutation", "tensor_clip_grad_norm") in cl_sites, cl_sites
assert all(s["kind"] != "allocation" for s in cl["result"]["lowered_facts"]["sites"]), cl
PY
count=$((count + 2))

# 4. ASan/UBSan leak and UB checks at -O0 and -O2 on grad_clip and tiny_transformer generate.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/tensor_m10/grad_clip.l001" --kind c >"$tmp/grad_clip.c"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/grad_clip.c" -lm -o "$tmp/gc-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/gc-asan$opt" >/dev/null
        count=$((count + 1))
    done

    units="$tmp/tr-simd.units"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined -DL001_TENSOR_BACKEND_SIMD \
            -I"$units" "$tmp/tr-simd.c" "$units"/l001_unit_*.c -lm -o "$tmp/tr-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/tr-asan$opt" generate "$tmp/ckpt-simd.json" "the   cat   the" >/dev/null
        count=$((count + 1))
    done
fi

# 5. Formatter checks.
"$tmp/l001c" fmt "$root/tests/fixtures/tensor_m10/grad_clip.l001" --check
"$tmp/l001c" fmt "$root/examples/tiny_transformer/src/tokenizer.l001" --check
"$tmp/l001c" fmt "$root/examples/tiny_transformer/src/layers.l001" --check
"$tmp/l001c" fmt "$root/examples/tiny_transformer/src/main.l001" --check
"$tmp/l001c" fmt "$root/examples/tiny_transformer/src/prediction.l001" --check
"$tmp/l001c" fmt "$root/examples/android_token_demo/model/main.l001" --check
count=$((count + 6))

echo 'M10 grad_norm/clip_grad_norm, pure-L001 text tokenizer, context-dependent prompt generation (cpu & simd), cost, sanitizer, and formatter checks passed'
echo "L001_CASES=$count"
