#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic \
    "$root/tests/manifest.cpp" "$root/compiler/manifest.cpp" \
    "$root/compiler/source.cpp" -o "$tmp/manifest-tests"
output="$("$tmp/manifest-tests" "$tmp")"
[[ "$output" =~ ^L001_CASES=([1-9][0-9]*)$ ]]
count="${BASH_REMATCH[1]}"

python3 - "$tmp/project/resolved.lock" <<'PY'
import sys
import tomllib

with open(sys.argv[1], "rb") as stream:
    lock = tomllib.load(stream)
assert lock["lock_version"] == 1
assert lock["hash_algorithm"] == "fnv1a64"
assert lock["toolchain"] == "unselected"
assert lock["project"] == "app"
assert len(lock["dependency"]) == 1
assert len(lock["native_source"]) == 2
assert len(lock["native_include_dir"]) == 1
assert len(lock["native_library"]) == 2
assert lock["native_library"][0]["kind"] == "name"
assert lock["native_library"][1]["kind"] == "file"
PY
count=$((count + 1))
echo 'local manifest, native path, and lock-data checks passed'
echo "L001_CASES=$count"
