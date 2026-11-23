#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

project_root="$(cd "$(dirname "$0")/.." && pwd)"
test_dir="$(mktemp -d)"
trap 'rm -rf "$test_dir"' EXIT

c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic \
    "$project_root/tests/parser.cpp" "$project_root/compiler/source.cpp" \
    "$project_root/compiler/lexer.cpp" "$project_root/compiler/parser.cpp" \
    -o "$test_dir/parser-tests"
bash "$(dirname "$0")/build_compiler.sh" "$test_dir/l001c"

output="$("$test_dir/parser-tests")"
[[ "$output" =~ ^L001_CASES=([1-9][0-9]*)$ ]] || { echo "$output" >&2; exit 1; }
count="${BASH_REMATCH[1]}"

for fixture in unsupported_enum; do
    source="$project_root/tests/fixtures/parser/$fixture.l001"
    "$test_dir/l001c" check "$source" >"$test_dir/stdout" 2>"$test_dir/stderr"
    [[ ! -s "$test_dir/stdout" && ! -s "$test_dir/stderr" ]]
    count=$((count + 1))
    "$test_dir/l001c" emit "$source" --kind mir >"$test_dir/stdout" 2>"$test_dir/stderr"
    [[ -s "$test_dir/stdout" && ! -s "$test_dir/stderr" ]]
    count=$((count + 1))
    "$test_dir/l001c" build "$source" -o "$test_dir/$fixture-build" --cc "${L001_TEST_CC:-gcc}" \
        >"$test_dir/stdout" 2>"$test_dir/stderr"
    "$test_dir/$fixture-build"
    count=$((count + 1))
done

for fixture in unsupported_record unsupported_while; do
    "$test_dir/l001c" check "$project_root/tests/fixtures/parser/$fixture.l001" \
        >"$test_dir/stdout" 2>"$test_dir/stderr"
    [[ ! -s "$test_dir/stdout" && ! -s "$test_dir/stderr" ]]
    count=$((count + 1))
done

"$test_dir/l001c" check "$project_root/tests/fixtures/parser/unsupported_if.l001" \
    >"$test_dir/stdout" 2>"$test_dir/stderr"
[[ ! -s "$test_dir/stdout" && ! -s "$test_dir/stderr" ]]
count=$((count + 1))

status=0
"$test_dir/l001c" emit "$project_root/tests/fixtures/parser/comparison_chain.l001" \
    >"$test_dir/stdout" 2>"$test_dir/stderr" || status=$?
[[ "$status" -eq 1 ]]
rg -q 'L001-SYN-006' "$test_dir/stderr"
[[ ! -s "$test_dir/stdout" ]]
count=$((count + 1))

echo "parser and M0 emission gate checks passed"
echo "L001_CASES=$count"
