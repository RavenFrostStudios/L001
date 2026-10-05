#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
required_suites=(
    tests/m0.sh
    tests/all_selftest.sh
    tests/source_lexer.sh
    tests/parser.sh
    tests/semantic.sh
    tests/mir.sh
    tests/scalar.sh
    tests/integer.sh
    tests/float.sh
    tests/bindings.sh
    tests/conditionals.sh
    tests/loops.sh
    tests/match_const.sh
    tests/m1_gate.sh
    tests/records.sh
    tests/enums.sh
    tests/option_result.sh
    tests/moves.sh
    tests/borrows.sh
    tests/cleanup.sh
    tests/text_runtime.sh
    tests/array_runtime.sh
    tests/question_mark.sh
    tests/m2_matrix.sh
    tests/layout.sh
    tests/modules.sh
    tests/effects.sh
    tests/manifest.sh
    tests/module_backend.sh
    tests/driver.sh
    tests/std_num.sh
    tests/std_array.sh
    tests/std_text.sh
    tests/console_process.sh
    tests/filesystem.sh
    tests/c_ffi.sh
    tests/m3_integration.sh
    tests/json_diagnostics.sh
    tests/formatter.sh
    tests/symbol_metadata.sh
    tests/inspect.sh
    tests/cost.sh
    tests/edit.sh
    tests/invalidation.sh
    tests/m4_gate.sh
    tests/reference_docs.sh
    tests/conformance.sh
    tests/differential_fuzz.sh
    tests/agent_harness.sh
    tests/runtime_harness.sh
    tests/local_handoff.sh
    tests/external_evidence.sh
    tests/external_cmake.sh
    tests/external_ci.sh
    tests/external_sanitizer.sh
    tests/external_runtime_measurements.sh
    tests/external_clang.sh
    tests/external_windows.sh
)

run_registered_suites() {
    local suite_root="$1"
    shift
    local suite output status line count reports total=0

    if (( $# == 0 )); then
        echo "no required suites are registered" >&2
        return 1
    fi

    for suite in "$@"; do
        if [[ ! -f "$suite_root/$suite" ]]; then
            echo "required suite is missing: $suite" >&2
            return 1
        fi

        if output="$(cd "$suite_root" && L001_TEST_CC="${L001_TEST_CC:-gcc}" \
                      L001_TEST_SUITE="$suite" bash "$suite" 2>&1)"; then
            :
        else
            status=$?
            printf '%s\n' "$output" >&2
            echo "suite failed (exit $status): $suite" >&2
            return 1
        fi

        printf '%s\n' "$output"
        count=0
        reports=0
        while IFS= read -r line; do
            if [[ "$line" == L001_CASES=* ]]; then
                reports=$((reports + 1))
                if [[ "$line" =~ ^L001_CASES=([1-9][0-9]*)$ ]]; then
                    count="${BASH_REMATCH[1]}"
                fi
            fi
        done <<< "$output"
        if (( reports != 1 || count == 0 )); then
            echo "suite must report exactly one positive L001_CASES count: $suite" >&2
            return 1
        fi
        total=$((total + count))
        echo "suite passed: $suite ($count cases)"
    done

    echo "L001_TOTAL_CASES=$total"
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
    compiler_dir="$(mktemp -d)"
    trap 'rm -rf "$compiler_dir"' EXIT
    bash "$project_root/tests/build_compiler.sh" "$compiler_dir/l001c"
    export L001_TEST_COMPILER="$compiler_dir/l001c"
    echo "L001_SUITE_BACKEND=${L001_TEST_CC:-gcc}"
    run_registered_suites "$project_root" "${required_suites[@]}"
fi
