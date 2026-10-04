#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

project_root="$(cd "$(dirname "$0")/.." && pwd)"
test_dir="$(mktemp -d)"
trap 'rm -rf "$test_dir"' EXIT

c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic \
    "$project_root/tests/semantic.cpp" "$project_root/compiler/source.cpp" \
    "$project_root/compiler/lexer.cpp" "$project_root/compiler/parser.cpp" \
    "$project_root/compiler/semantic.cpp" -o "$test_dir/semantic-tests"
output="$("$test_dir/semantic-tests")"
[[ "$output" =~ L001_CASES=([1-9][0-9]*) ]] || { echo "$output" >&2; exit 1; }
count="${BASH_REMATCH[1]}"

bash "$(dirname "$0")/build_compiler.sh" "$test_dir/l001c"
"$test_dir/l001c" check "$project_root/examples/m0_exit.l001" --dump-hir >"$test_dir/hir.txt"
rg -q '^.* binary @.* type=' "$test_dir/hir.txt"
rg -q '^.* call @.* type=.* symbol=' "$test_dir/hir.txt"
echo "semantic identity, source-map, and checked HIR checks passed"
echo "L001_CASES=$((count + 2))"
