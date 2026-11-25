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

# 1. Debug and release builds + independent Python math oracle verification (zero Tensor, verifies automatic -lm link).
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$root/tests/fixtures/std_math/ops.l001" \
        -o "$tmp/math-$profile" --cc "$cc" "${flags[@]}"
    "$tmp/math-$profile" >"$tmp/math-$profile.out"
    python3 "$root/tests/std_math.py" <"$tmp/math-$profile.out" >/dev/null
    count=$((count + 1))
done

# 2. Inspect cost classification: std.math.* is zero-allocation and zero-mutation.
"$tmp/l001c" inspect cost std_math_ops.cosine_schedule \
    "$root/tests/fixtures/std_math/ops.l001" --json --max-items 16 >"$tmp/cost_math.json"
python3 - "$tmp/cost_math.json" <<'PY'
import json, sys
r = json.load(open(sys.argv[1], encoding="utf-8"))
assert r["status"] == "ok", r
sites = r["result"]["lowered_facts"]["sites"]
assert all(s["kind"] not in ("allocation", "mutation") for s in sites), sites
PY
count=$((count + 1))

# 3. ASan/UBSan leak and UB checks at -O0 and -O2.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/std_math/ops.l001" --kind c >"$tmp/ops.c"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/ops.c" -lm -o "$tmp/math-asan$opt"
        "$tmp/math-asan$opt" >"$tmp/math-asan$opt.out"
        python3 "$root/tests/std_math.py" <"$tmp/math-asan$opt.out" >/dev/null
        count=$((count + 1))
    done
fi

# 4. Formatter check.
"$tmp/l001c" fmt "$root/tests/fixtures/std_math/ops.l001" --check
count=$((count + 1))

echo 'std.math pure F64 primitives (sqrt/exp/ln/cos/sin/pow/abs/min/max/floor/ceil/is_finite), oracle, cost, sanitizer, and formatter checks passed'
echo "L001_CASES=$count"
