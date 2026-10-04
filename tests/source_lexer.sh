#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

project_root="$(cd "$(dirname "$0")/.." && pwd)"
test_dir="$(mktemp -d)"
trap 'rm -rf "$test_dir"' EXIT

c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -I"$project_root/compiler" \
    "$project_root/tests/source_lexer.cpp" "$project_root/compiler/source.cpp" \
    "$project_root/compiler/lexer.cpp" -o "$test_dir/source_lexer"
"$test_dir/source_lexer"
