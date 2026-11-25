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

# 1. Debug and release builds & runtime assertions (22 cases inside utils.l001).
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$root/tests/fixtures/std_text/utils.l001" \
        -o "$tmp/utils-$profile" --cc "$cc" "${flags[@]}"
    out="$("$tmp/utils-$profile")"
    [[ "$out" == "STD_TEXT_UTILS_OK" ]]
    count=$((count + 1))
done

# 2. Inspect cost classification: starts_with/ends_with/contains are zero-alloc; split allocates.
"$tmp/l001c" inspect cost std_text_utils.check_search_only \
    "$root/tests/fixtures/std_text/utils.l001" --json --max-items 16 >"$tmp/cost_search.json"
"$tmp/l001c" inspect cost std_text_utils.check_split_only \
    "$root/tests/fixtures/std_text/utils.l001" --json --max-items 16 >"$tmp/cost_split.json"
python3 - "$tmp/cost_search.json" "$tmp/cost_split.json" <<'PY'
import json, sys
s_r = json.load(open(sys.argv[1], encoding="utf-8"))
sp_r = json.load(open(sys.argv[2], encoding="utf-8"))
assert s_r["status"] == "ok" and sp_r["status"] == "ok"
assert all(s["kind"] != "allocation" for s in s_r["result"]["lowered_facts"]["sites"]), s_r
sp_sites = {(s["kind"], s["operation"]) for s in sp_r["result"]["lowered_facts"]["sites"]}
assert ("allocation", "text_split") in sp_sites, sp_sites
PY
count=$((count + 2))

# 3. ASan/UBSan leak and UB verification at -O0 and -O2.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/std_text/utils.l001" --kind c >"$tmp/utils.c"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined "$tmp/utils.c" -lm -o "$tmp/utils-asan$opt"
        out="$(ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$tmp/utils-asan$opt")"
        [[ "$out" == "STD_TEXT_UTILS_OK" ]]
        count=$((count + 1))
    done
fi

# 4. Formatter check.
"$tmp/l001c" fmt "$root/tests/fixtures/std_text/utils.l001" --check
count=$((count + 1))

echo 'std.text starts_with, ends_with, contains, trim, split (ASCII/Unicode/empty-delim), cost, sanitizer, and formatter checks passed'
echo "L001_CASES=$count"
