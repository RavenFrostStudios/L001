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

# 1. Debug and release builds + execution against live host env and cwd.
workdir="$tmp/work_dir_sub"
mkdir -p "$workdir"
expected_cwd="$(cd "$workdir" && pwd -P)"

for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$root/tests/fixtures/env_path/smoke.l001" \
        -o "$tmp/smoke-$profile" --cc "$cc" "${flags[@]}"
    out="$(cd "$workdir" && L001_TEST_ENV_KEY='hello_日本語_world' L001_TEST_ENV_EMPTY='' "$tmp/smoke-$profile")"
    [[ "$out" == "CWD=$expected_cwd" ]]
    count=$((count + 1))
done

# 2. Pure function calling std.env.* without !{io} must be rejected with L001-EFFECT-002.
status=0
"$tmp/l001c" check "$root/tests/fixtures/env_path/pure_reject_env.l001" >"$tmp/eff.out" 2>"$tmp/eff.err" || status=$?
[[ "$status" -eq 1 ]] && rg -Fq "L001-EFFECT-002" "$tmp/eff.err"
count=$((count + 1))

# 3. Inspect cost classification: std.path.is_absolute is zero-alloc; std.env.get allocates.
"$tmp/l001c" inspect cost env_path_smoke.check_abs_only \
    "$root/tests/fixtures/env_path/smoke.l001" --json --max-items 16 >"$tmp/cost_abs.json"
"$tmp/l001c" inspect cost env_path_smoke.check_env_only \
    "$root/tests/fixtures/env_path/smoke.l001" --json --max-items 16 >"$tmp/cost_env.json"
python3 - "$tmp/cost_abs.json" "$tmp/cost_env.json" <<'PY'
import json, sys
abs_r = json.load(open(sys.argv[1], encoding="utf-8"))
env_r = json.load(open(sys.argv[2], encoding="utf-8"))
assert abs_r["status"] == "ok" and env_r["status"] == "ok"
assert all(s["kind"] != "allocation" for s in abs_r["result"]["lowered_facts"]["sites"]), abs_r
env_sites = {(s["kind"], s["operation"]) for s in env_r["result"]["lowered_facts"]["sites"]}
assert ("allocation", "env_get") in env_sites, env_sites
PY
count=$((count + 2))

# 4. ASan/UBSan leak and UB verification at -O0 and -O2.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/env_path/smoke.l001" --kind c >"$tmp/smoke.c"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/smoke.c" -lm -o "$tmp/smoke-asan$opt"
        out="$(cd "$workdir" && ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            L001_TEST_ENV_KEY='hello_日本語_world' L001_TEST_ENV_EMPTY='' "$tmp/smoke-asan$opt")"
        [[ "$out" == "CWD=$expected_cwd" ]]
        count=$((count + 1))
    done
fi

# 5. Formatter checks.
"$tmp/l001c" fmt "$root/tests/fixtures/env_path/smoke.l001" --check
"$tmp/l001c" fmt "$root/tests/fixtures/env_path/pure_reject_env.l001" --check
count=$((count + 2))

echo 'std.env (get, current_dir, !{io} enforcement) and pure std.path (join, is_absolute, file_name, parent, extension, Unicode, sanitizer, cost) checks passed'
echo "L001_CASES=$count"
