#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

project_root="$(cd "$(dirname "$0")/.." && pwd)"
test_dir="$(mktemp -d)"
trap 'rm -rf "$test_dir"' EXIT

c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic \
    "$project_root/tests/mir.cpp" "$project_root/compiler/source.cpp" \
    "$project_root/compiler/lexer.cpp" "$project_root/compiler/parser.cpp" \
    "$project_root/compiler/semantic.cpp" "$project_root/compiler/scalar.cpp" "$project_root/compiler/mir.cpp" "$project_root/compiler/mir_lower.cpp" "$project_root/compiler/mir_verify.cpp" "$project_root/compiler/manifest.cpp" \
    -o "$test_dir/mir-tests"
output="$("$test_dir/mir-tests")"
[[ "$output" =~ L001_CASES=([1-9][0-9]*) ]] || { echo "$output" >&2; exit 1; }
count="${BASH_REMATCH[1]}"

bash "$(dirname "$0")/build_compiler.sh" "$test_dir/l001c"

for profile in debug release; do
    flags=()
    [[ "$profile" == release ]] && flags+=(--release)
    for fixture in arg_order binary_order right_after_left; do
        executable="$test_dir/$fixture-$profile"
        "$test_dir/l001c" build "$project_root/tests/fixtures/mir/$fixture.l001" \
            -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        status=0
        "$executable" >"$test_dir/stdout" 2>"$test_dir/stderr" || status=$?
        [[ "$status" -eq 101 ]] || { echo "$fixture $profile: expected trap exit 101, got $status" >&2; exit 1; }
        expected_line=2
        [[ "$fixture" == right_after_left ]] && expected_line=3
        [[ "$(<"$test_dir/stderr")" == "L001 runtime trap at source line $expected_line" ]] || {
            echo "$fixture $profile: wrong evaluation order" >&2
            exit 1
        }
        [[ ! -s "$test_dir/stdout" ]]
        count=$((count + 1))
    done
done

echo "MIR verifier and GCC evaluation-order checks passed"
echo "L001_CASES=$count"
