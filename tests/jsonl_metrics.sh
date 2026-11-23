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

# Formatter check on all project sources.
for src in "$root"/examples/jsonl_metrics/src/*.l001; do
    "$tmp/l001c" fmt "$src" --check
    count=$((count + 1))
done

# Build debug and release native binaries.
"$tmp/l001c" build "$root/examples/jsonl_metrics" -o "$tmp/jsonl-debug" --cc "$cc"
"$tmp/l001c" build "$root/examples/jsonl_metrics" -o "$tmp/jsonl-release" --cc "$cc" --release

# Differential oracle + negative paths + zero-Python deployment.
py_out="$(python3 "$root/tests/jsonl_metrics.py" "$tmp/jsonl-debug" "$tmp/jsonl-release")"
[[ "$py_out" =~ JSONL_METRICS_CASES=([1-9][0-9]*) ]] || { echo "$py_out" >&2; exit 1; }
count=$((count + BASH_REMATCH[1]))

# ASan/UBSan leak and UB verification at -O0 and -O2 across all generated C units.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    units="$tmp/jsonl-debug.units"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined \
            -I"$units" "$tmp/jsonl-debug.c" "$units"/l001_unit_*.c \
            -lm -o "$tmp/jsonl-asan$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            python3 "$root/tests/jsonl_metrics.py" "$tmp/jsonl-asan$opt" "$tmp/jsonl-asan$opt" >/dev/null
        count=$((count + 1))
    done
fi

echo 'Track A jsonl_metrics streaming fs + std.json + Map + match exprs + oracle + sanitizer + zero-Python deployment passed'
echo "L001_CASES=$count"
