#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

project_root="$(cd "$(dirname "$0")/.." && pwd)"
source "$project_root/tests/all.sh"
fixture_root="$project_root/tests/fixtures/suite_registry"
case_count=0

expect_failure() {
    local suite="$1"
    local expected="$2"
    local output status=0
    output="$(run_registered_suites "$fixture_root" "$suite" 2>&1)" || status=$?
    if (( status == 0 )); then
        echo "fixture unexpectedly passed: $suite" >&2
        exit 1
    fi
    if [[ "$output" != *"$expected"* ]]; then
        echo "fixture failed for the wrong reason: $suite" >&2
        printf '%s\n' "$output" >&2
        exit 1
    fi
    case_count=$((case_count + 1))
}

expect_failure missing.sh "required suite is missing"
expect_failure suite-zero.sh "suite must report exactly one positive L001_CASES count"
expect_failure suite-fail.sh "suite failed (exit 7)"
expect_failure suite-no-count.sh "suite must report exactly one positive L001_CASES count"

output="$(run_registered_suites "$fixture_root" suite-ok.sh)"
if [[ "$output" != *"L001_TOTAL_CASES=2"* ]]; then
    echo "positive fixture was not counted" >&2
    exit 1
fi
case_count=$((case_count + 1))

for requested in '' clang; do
    output="$(L001_TEST_CC="$requested" run_registered_suites "$fixture_root" suite-backend.sh)"
    expected="${requested:-gcc}"
    [[ "$output" == *"L001_BACKEND=$expected"* && "$output" == *"L001_TOTAL_CASES=1"* ]]
    case_count=$((case_count + 1))
done

echo "Aggregate self-tests passed"
echo "L001_CASES=$case_count"
