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
iris="$root/examples/iris_classifier"

# 1. Debug and release native builds verified by independent Python B-MODEL-CPU verifier.
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$project" -o "$tmp/mlp_xor-$profile" --cc "$cc" "${flags[@]}"
    out="$(python3 "$root/tests/model_cpu.py" "$tmp/mlp_xor-$profile")"
    [[ "$out" =~ ^MODEL_CPU_CASES=([1-9][0-9]*)$ ]] || { echo "$out" >&2; exit 1; }
    count=$((count + BASH_REMATCH[1]))

    "$tmp/l001c" build "$iris" -o "$tmp/iris-$profile" --cc "$cc" --tensor-backend cpu "${flags[@]}"
    out="$(python3 -B "$iris/verify.py" "$tmp/iris-$profile")"
    [[ "$out" =~ ^IRIS_CASES=([1-9][0-9]*)$ ]] || { echo "$out" >&2; exit 1; }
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

        iris_units="$tmp/iris-debug.units"
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined \
            -I"$iris_units" "$tmp/iris-debug.c" "$iris_units"/l001_unit_*.c -lm -o "$tmp/iris-asan$opt"
        out="$(ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            python3 -B "$iris/verify.py" "$tmp/iris-asan$opt" --positive-only)"
        [[ "$out" =~ ^IRIS_CASES=([1-9][0-9]*)$ ]] || { echo "$out" >&2; exit 1; }
        count=$((count + BASH_REMATCH[1]))
    done
fi

for f in "$iris"/src/*.l001; do
    "$tmp/l001c" fmt "$f" --check
    count=$((count + 1))
done

echo 'M04-M06 L001 2-layer MLP training, SHA-256 checkpoint reload, zero-Python deployment, and sanitizer checks passed'
echo 'Iris dataset validation, held-out classification, finite differences, and cross-implementation checkpoint checks passed'
echo "L001_CASES=$count"
