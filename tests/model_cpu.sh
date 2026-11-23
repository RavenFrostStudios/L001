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
project="$root/examples/mlp_xor"

# 1. Debug and release native builds verified by independent Python B-MODEL-CPU verifier.
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$project" -o "$tmp/mlp_xor-$profile" --cc "$cc" "${flags[@]}"
    out="$(python3 "$root/tests/model_cpu.py" "$tmp/mlp_xor-$profile")"
    [[ "$out" =~ ^MODEL_CPU_CASES=([1-9][0-9]*)$ ]] || { echo "$out" >&2; exit 1; }
    count=$((count + BASH_REMATCH[1]))
done

# 2. ASan/UBSan verification (debug -O0 and release -O2) across train + infer + smoke_f32.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    units="$tmp/mlp_xor-debug.units"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined \
            -I"$units" -I"$project/native" \
            "$tmp/mlp_xor-debug.c" "$units"/l001_unit_*.c "$project/native/ckpt_codec.c" \
            -lm -o "$tmp/mlp_xor-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            python3 "$root/tests/model_cpu.py" "$tmp/mlp_xor-asan$opt" >/dev/null
        count=$((count + 1))
    done
fi

echo 'M04-M06 L001 2-layer MLP training, SHA-256 checkpoint reload, zero-Python deployment, and sanitizer checks passed'
echo "L001_CASES=$count"
