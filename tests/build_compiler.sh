#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
output="$1"
if [[ -n "${L001_TEST_COMPILER:-}" ]]; then
    [[ -x "$L001_TEST_COMPILER" ]] || { echo 'shared test compiler is missing' >&2; exit 1; }
    cp "$L001_TEST_COMPILER" "$output"
else
    c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic \
        "$root/compiler/main.cpp" "$root/compiler/checker.cpp" "$root/compiler/source.cpp" \
        "$root/compiler/lexer.cpp" "$root/compiler/parser.cpp" "$root/compiler/formatter.cpp" \
        "$root/compiler/semantic.cpp" "$root/compiler/metadata.cpp" "$root/compiler/inspect.cpp" "$root/compiler/edit.cpp" "$root/compiler/invalidation.cpp" "$root/compiler/scalar.cpp" \
        "$root/compiler/mir.cpp" "$root/compiler/mir_lower.cpp" "$root/compiler/mir_verify.cpp" "$root/compiler/manifest.cpp" -o "$output"
fi
