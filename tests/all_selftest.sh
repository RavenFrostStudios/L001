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

duration_pattern='^L001_SUITE_DURATION suite=([^ ]+) status=([a-z_]+) elapsed_ms=([0-9]+) clock=([a-z0-9-]+)$'

# Expects exactly one well-formed duration record for the suite with the given
# status and a nonnegative integer elapsed_ms.
expect_duration() {
    local output="$1" suite="$2" status="$3"
    local line matches=0
    while IFS= read -r line; do
        if [[ "$line" == L001_SUITE_DURATION* ]]; then
            if [[ ! "$line" =~ $duration_pattern ]]; then
                echo "malformed duration record: $line" >&2
                exit 1
            fi
            if [[ "${BASH_REMATCH[1]}" == "$suite" && "${BASH_REMATCH[2]}" == "$status" ]]; then
                matches=$((matches + 1))
            fi
        fi
    done <<< "$output"
    if (( matches != 1 )); then
        echo "expected one $status duration record for $suite, found $matches" >&2
        printf '%s\n' "$output" >&2
        exit 1
    fi
    case_count=$((case_count + 1))
}

expect_failure missing.sh "required suite is missing"
expect_failure suite-zero.sh "suite must report exactly one positive L001_CASES count"
expect_failure suite-fail.sh "suite failed (exit 7)"
expect_failure suite-no-count.sh "suite must report exactly one positive L001_CASES count"

output="$(run_registered_suites "$fixture_root" missing.sh 2>&1)" && exit 1
if [[ "$output" == *L001_SUITE_DURATION* ]]; then
    echo "missing suite must not report a duration" >&2
    exit 1
fi
case_count=$((case_count + 1))
for pair in suite-fail.sh:failed suite-zero.sh:invalid_count suite-no-count.sh:invalid_count; do
    status=0
    output="$(run_registered_suites "$fixture_root" "${pair%%:*}" 2>&1)" || status=$?
    (( status != 0 )) || { echo "timing turned a failing suite into success: ${pair%%:*}" >&2; exit 1; }
    if [[ "$output" == *"suite passed:"* || "$output" == *"L001_TOTAL_CASES="* ]]; then
        echo "non-passing suite reported success: ${pair%%:*}" >&2
        exit 1
    fi
    expect_duration "$output" "${pair%%:*}" "${pair##*:}"
done

output="$(run_registered_suites "$fixture_root" suite-ok.sh suite-backend.sh 2>&1)"
for suite in suite-ok.sh suite-backend.sh; do
    expect_duration "$output" "$suite" passed
done
[[ "$output" =~ L001_SUITES_ELAPSED_MS=([0-9]+) && "$output" == *"L001_TOTAL_CASES=3"* ]] || {
    echo "aggregate elapsed or case total missing" >&2
    exit 1
}
case_count=$((case_count + 1))

# A failure after a passing suite still fails closed with its own record.
status=0
output="$(run_registered_suites "$fixture_root" suite-ok.sh suite-fail.sh 2>&1)" || status=$?
(( status != 0 )) && [[ "$output" != *L001_TOTAL_CASES=* ]] || { echo "mixed run did not fail closed" >&2; exit 1; }
expect_duration "$output" suite-ok.sh passed
expect_duration "$output" suite-fail.sh failed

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

# Deterministic fake clocks (no sleeps): the first call is a suite start and the
# second its end. Bad timing must fail closed with no duration or passed verdict.
fake_clock_script=()
# Command substitutions run in subshells, so drive the clock through a file.
fake_clock_file="$(mktemp)"
trap 'rm -f "$fake_clock_file"' EXIT
l001_monotonic_ms() {
    local n value
    n="$(<"$fake_clock_file")"
    echo $((n + 1)) > "$fake_clock_file"
    value="${fake_clock_script[$n]:-}"
    [[ -n "$value" ]] || return 1
    echo "$value"
}

expect_bad_timing() {
    local suite="$1" expected="$2" status=0 output
    shift 2
    fake_clock_script=("$@")
    echo 0 > "$fake_clock_file"
    output="$(run_registered_suites "$fixture_root" "$suite" 2>&1)" || status=$?
    if (( status == 0 )); then
        echo "bad timing allowed success: $suite ${fake_clock_script[*]}" >&2
        exit 1
    fi
    if [[ "$output" != *"$expected"* || "$output" == *L001_SUITE_DURATION* \
          || "$output" == *"suite passed:"* || "$output" == *L001_TOTAL_CASES=* ]]; then
        echo "bad timing handled wrongly: $suite ${fake_clock_script[*]}" >&2
        printf '%s\n' "$output" >&2
        exit 1
    fi
    if [[ "$suite" == suite-fail.sh &&
          ( "$output" != *"L001_CASES=1"* || "$output" != *"suite failed (exit 7)"* ) ]]; then
        echo "clock failure hid the original command failure" >&2
        exit 1
    fi
    case_count=$((case_count + 1))
}

# Success branch (suite-ok.sh) and failure branch (suite-fail.sh).
for suite in suite-ok.sh suite-fail.sh; do
    expect_bad_timing "$suite" "suite timing clock was not monotonic" "boottime-10ms 5000" "python-monotonic 9000"
    expect_bad_timing "$suite" "suite timing clock was not monotonic" "boottime-10ms 5000" "boottime-10ms 4990"
    expect_bad_timing "$suite" "suite timing clock was not monotonic" "boottime-10ms 5000" "boottime-10ms invalid"
    expect_bad_timing "$suite" "no monotonic clock is available" "boottime-10ms 5000"
done

# Sanity: a sane fake clock still yields the exact deterministic duration.
fake_clock_script=("boottime-10ms 5000" "boottime-10ms 5040")
echo 0 > "$fake_clock_file"
output="$(run_registered_suites "$fixture_root" suite-ok.sh 2>&1)"
[[ "$output" == *"L001_SUITE_DURATION suite=suite-ok.sh status=passed elapsed_ms=40 clock=boottime-10ms"* ]] || exit 1
fake_clock_script=("boottime-10ms 5000" "boottime-10ms 5040")
echo 0 > "$fake_clock_file"
status=0
output="$(run_registered_suites "$fixture_root" suite-fail.sh 2>&1)" || status=$?
(( status != 0 )) && [[ "$output" == *"status=failed elapsed_ms=40 clock=boottime-10ms"* ]] || exit 1
case_count=$((case_count + 2))

# The no-suites error must come before any clock probing.
fake_clock_script=()
echo 0 > "$fake_clock_file"
output="$(run_registered_suites "$fixture_root" 2>&1)" && exit 1
[[ "$output" == *"no required suites are registered"* && "$(<"$fake_clock_file")" == 0 ]] || exit 1
case_count=$((case_count + 1))

echo "Aggregate self-tests passed"
echo "L001_CASES=$case_count"
