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
    tests/match_expr.sh
    tests/m1_gate.sh
    tests/records.sh
    tests/enums.sh
    tests/option_result.sh
    tests/moves.sh
    tests/borrows.sh
    tests/cleanup.sh
    tests/text_runtime.sh
    tests/array_runtime.sh
    tests/array_owned.sh
    tests/map_runtime.sh
    tests/std_json.sh
    tests/question_mark.sh
    tests/option_try_and_extend.sh
    tests/m2_matrix.sh
    tests/layout.sh
    tests/modules.sh
    tests/effects.sh
    tests/manifest.sh
    tests/module_backend.sh
    tests/driver.sh
    tests/std_num.sh
    tests/std_math.sh
    tests/std_array.sh
    tests/std_text.sh
    tests/std_text_slicing.sh
    tests/std_text_utils.sh
    tests/console_process.sh
    tests/std_env_path.sh
    tests/filesystem.sh
    tests/std_fs_dir.sh
    tests/c_ffi.sh
    tests/c_lib_export.sh
    tests/native_test_runner.sh
    tests/io_capabilities.sh
    tests/native_resources.sh
    tests/tensor_autodiff.sh
    tests/tensor_m07a.sh
    tests/tensor_m08.sh
    tests/tensor_m09.sh
    tests/tensor_m10.sh
    tests/tensor_gpu.sh
    tests/model_cpu.sh
    tests/jsonl_metrics.sh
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
    tests/gemini_adapter.sh
    tests/xai_adapter.sh
    tests/agent_comparison.sh
    tests/agent_study.sh
    tests/agent_numeric.sh
    tests/agent_arrays.sh
    tests/agent_remaining.sh
    tests/runtime_harness.sh
    tests/local_handoff.sh
    tests/external_evidence.sh
    tests/external_cmake.sh
    tests/external_ci.sh
    tests/external_sanitizer.sh
    tests/external_runtime_measurements.sh
    tests/external_clang.sh
    tests/external_windows.sh
    tests/seed_compiler.sh
    tests/asset_audit.sh
    tests/local_packages.sh
    tests/library_check.sh
    tests/constant_tools.sh
    tests/numeric_consistency.sh
    tests/external_local_suite.sh
    tests/external_reconciliation.sh
    tests/external_input_impact.sh
    tests/app_reference.sh
    tests/app_differential.sh
    tests/app_deployment.sh
    tests/app_measurement_contract.sh
    tests/model_evidence_schema.sh
    tests/model_independent_oracle.sh
    tests/model_gradient_protocol.sh
    tests/model_checkpoint_receipts.sh
    tests/model_workflow_runner.sh
    tests/model_handoff.sh
)

# Prints "<clock-name> <integer-milliseconds>" from a monotonic source, or
# returns nonzero when none is available. /proc/uptime has 10 ms resolution.
l001_monotonic_ms() {
    local up _rest
    if [[ -r /proc/uptime ]] && read -r up _rest < /proc/uptime \
       && [[ "$up" =~ ^([0-9]+)\.([0-9][0-9])$ ]]; then
        echo "boottime-10ms $(( 10#${BASH_REMATCH[1]} * 1000 + 10#${BASH_REMATCH[2]} * 10 ))"
        return 0
    fi
    local py ns
    for py in python3 python; do
        if command -v "$py" >/dev/null 2>&1 \
           && ns="$("$py" -c 'import time; print(time.monotonic_ns())' 2>/dev/null)" \
           && [[ "$ns" =~ ^[0-9]+$ ]]; then
            echo "python-monotonic $(( ns / 1000000 ))"
            return 0
        fi
    done
    return 1
}

# Duration diagnostics are measurements of local suite wall time only; they are
# not provider generation time or benchmark evidence. Clock failures fail closed.
l001_duration_record() {
    printf 'L001_SUITE_DURATION suite=%s status=%s elapsed_ms=%s clock=%s\n' "$@"
}

# Prints the integer milliseconds elapsed since "<clock> <t0>" and fails closed
# when no clock exists, the clock source changed, or time went backwards.
l001_elapsed_since() {
    local clock="$1" t0="$2" suite="$3" end_info
    if ! end_info="$(l001_monotonic_ms)"; then
        echo "no monotonic clock is available for suite timing" >&2
        return 1
    fi
    if [[ "${end_info% *}" != "$clock" || ! "${end_info#* }" =~ ^[0-9]+$ ]] \
       || (( ${end_info#* } < t0 )); then
        echo "suite timing clock was not monotonic: $suite" >&2
        return 1
    fi
    echo "$(( ${end_info#* } - t0 ))"
}

run_registered_suites() {
    local suite_root="$1"
    shift
    local suite output status line count reports total=0
    local clock t0 elapsed total_ms=0 start_info

    if (( $# == 0 )); then
        echo "no required suites are registered" >&2
        return 1
    fi

    for suite in "$@"; do
        if [[ ! -f "$suite_root/$suite" ]]; then
            echo "required suite is missing: $suite" >&2
            return 1
        fi

        if ! start_info="$(l001_monotonic_ms)" || [[ ! "${start_info#* }" =~ ^[0-9]+$ ]]; then
            echo "no monotonic clock is available for suite timing" >&2
            return 1
        fi
        clock="${start_info% *}"
        t0="${start_info#* }"
        if output="$(cd "$suite_root" && L001_TEST_CC="${L001_TEST_CC:-gcc}" \
                      L001_TEST_SUITE="$suite" bash "$suite" 2>&1)"; then
            :
        else
            status=$?
            printf '%s\n' "$output" >&2
            if ! elapsed="$(l001_elapsed_since "$clock" "$t0" "$suite")"; then
                echo "suite failed (exit $status): $suite" >&2
                return 1
            fi
            l001_duration_record "$suite" failed "$elapsed" "$clock" >&2
            echo "suite failed (exit $status): $suite" >&2
            return 1
        fi

        elapsed="$(l001_elapsed_since "$clock" "$t0" "$suite")" || return 1
        total_ms=$((total_ms + elapsed))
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
            l001_duration_record "$suite" invalid_count "$elapsed" "$clock" >&2
            echo "suite must report exactly one positive L001_CASES count: $suite" >&2
            return 1
        fi
        total=$((total + count))
        l001_duration_record "$suite" passed "$elapsed" "$clock"
        echo "suite passed: $suite ($count cases)"
    done

    echo "L001_SUITES_ELAPSED_MS=$total_ms"
    echo "L001_TOTAL_CASES=$total"
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
    python3 "$project_root/tests/external/source_privacy.py" --root "$project_root"
    compiler_dir="$(mktemp -d)"
    trap 'rm -rf "$compiler_dir"' EXIT
    bash "$project_root/tests/build_compiler.sh" "$compiler_dir/l001c"
    export L001_TEST_COMPILER="$compiler_dir/l001c"
    echo "L001_SUITE_BACKEND=${L001_TEST_CC:-gcc}"
    run_registered_suites "$project_root" "${required_suites[@]}"
fi
