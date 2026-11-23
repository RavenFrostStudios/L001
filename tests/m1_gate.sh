#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

bash "$(dirname "$0")/build_compiler.sh" "$tmp/l001c"
c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic "$root/tests/m1_oracle.cpp" -o "$tmp/oracle"
count=0

run_source() {
    local expected="$1" source="$2" profile status executable
    printf '%s\n' "$source" > "$tmp/probe.l001"
    for profile in debug release; do
        executable="$tmp/probe-$profile"
        local flags=()
        [[ "$profile" == release ]] && flags+=(--release)
        "$tmp/l001c" build "$tmp/probe.l001" -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        status=0
        "$executable" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        if [[ "$expected" == trap ]]; then
            [[ "$status" -eq 101 ]] &&
                rg -q '^L001 runtime trap at source line [1-9][0-9]*' "$tmp/stderr" || {
                echo "M1 ($profile): expected trap, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        else
            [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
                echo "M1 ($profile): expected $expected, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        fi
        count=$((count + 1))
    done
}

run_oracle() {
    local operation="$1" a="$2" b="$3" expected definitions entry
    expected="$("$tmp/oracle" "$operation" "$a" "$b")"
    [[ "$expected" == trap || "$expected" =~ ^([0-9]|[1-9][0-9]|1[0-9][0-9]|2[0-5][0-5])$ ]] || {
        echo "oracle returned invalid status: $operation $a $b = $expected" >&2
        exit 1
    }
    case "$operation" in
        factorial)
            definitions='fn solve(n: I32) -> I32 {
    var product: I32 = 1; var k: I32 = 2;
    while k <= n { product = product * k; k = k + 1; }
    return product % 97;
}'
            entry="return solve($a);" ;;
        fibonacci)
            definitions='fn solve(n: I32) -> I32 {
    if n < 2 { return n; }
    return solve(n - 1) + solve(n - 2);
}'
            entry="return solve($a);" ;;
        gcd)
            definitions='fn solve(a: I32, b: I32) -> I32 {
    if b == 0 { return a; }
    return solve(b, a % b);
}'
            entry="return solve($a, $b);" ;;
        odd_sum)
            definitions='fn solve(n: I32) -> I32 {
    var total: I32 = 0;
    for i in 0 .. n {
        if i % 2 == 0 { continue; }
        if i >= 7 { break; }
        total = total + std.num.to_i32_or_trap(i);
    }
    return total;
}'
            entry="return solve($a);" ;;
        prime)
            definitions='fn solve(n: I32) -> Bool {
    if n < 2 { return false; }
    var divisor: I32 = 2;
    while divisor * divisor <= n {
        if n % divisor == 0 { return false; }
        divisor = divisor + 1;
    }
    return true;
}'
            entry="if solve($a) { return 1; } else { return 0; }" ;;
        i8_mul)
            definitions='fn solve(a: I8, b: I8) -> I8 { return a * b; }'
            entry="return std.num.to_i32_or_trap(solve($a, $b)) + 128;" ;;
        i32_div)
            definitions='fn solve(a: I32, b: I32) -> I32 { return a / b; }'
            entry="return solve($a, $b) + 128;" ;;
        i32_mod)
            definitions='fn solve(a: I32, b: I32) -> I32 { return a % b; }'
            entry="return solve($a, $b) + 128;" ;;
        u8_add)
            definitions='fn solve(a: U8, b: U8) -> U8 { return a + b; }'
            entry="return std.num.to_i32_or_trap(solve($a, $b));" ;;
        u8_shl)
            definitions='fn solve(a: U8, b: U8) -> U8 { return a << b; }'
            entry="return std.num.to_i32_or_trap(solve($a, $b));" ;;
        *) echo "unknown M1 oracle operation: $operation" >&2; exit 1 ;;
    esac
    run_source "$expected" "$(printf 'module m1;\n%s\nfn main() -> I32 { %s }' "$definitions" "$entry")"
}

run_source 143 "$(<"$root/tests/fixtures/m1/algorithms.l001")"

for n in 0 1 2 3 5 8; do run_oracle factorial "$n" 0; done
for n in 0 1 2 5 8 12; do run_oracle fibonacci "$n" 0; done
for pair in '0 0' '84 30' '200 55' '17 13' '180 48'; do
    read -r a b <<< "$pair"
    run_oracle gcd "$a" "$b"
done
for n in 0 1 2 5 8 15; do run_oracle odd_sum "$n" 0; done
for n in 0 1 2 3 4 9 17 49 50; do run_oracle prime "$n" 0; done
for pair in '-128 -1' '-3 7' '11 12' '-4 -5' '0 127'; do
    read -r a b <<< "$pair"
    run_oracle i8_mul "$a" "$b"
done
for pair in '-7 3' '7 -3' '100 0' '-100 10'; do
    read -r a b <<< "$pair"
    run_oracle i32_div "$a" "$b"
    run_oracle i32_mod "$a" "$b"
done
for pair in '254 1' '255 1' '0 0' '100 155'; do
    read -r a b <<< "$pair"
    run_oracle u8_add "$a" "$b"
done
for pair in '1 7' '1 8' '255 1' '1 9'; do
    read -r a b <<< "$pair"
    run_oracle u8_shl "$a" "$b"
done

reject_fixture() {
    local fixture="$1" code="$2" line="$3" column="${4:-}" status=0 path
    path="$root/tests/fixtures/m1/$fixture.l001"
    "$tmp/l001c" build "$path" -o "$tmp/rejected" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 && ! -s "$tmp/stdout" &&
       ! -e "$tmp/rejected" && ! -e "$tmp/rejected.c" ]] &&
        rg -Fq "$code" "$tmp/stderr" &&
        rg -q "^.*${fixture}\.l001\"?:${line}:${column:-[1-9][0-9]*}: error" "$tmp/stderr" || {
        echo "M1 negative fixture failed: $fixture" >&2
        sed -n '1,8p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

reject_fixture invalid_syntax L001-SYN 3 22
reject_fixture invalid_match L001-SYN 3
reject_fixture invalid_for L001-SYN 3
reject_fixture invalid_const L001-SYN 2
for fixture in unsupported_record unsupported_enum unsupported_array; do
    "$tmp/l001c" build "$root/tests/fixtures/m1/$fixture.l001" \
        -o "$tmp/$fixture" --cc "${L001_TEST_CC:-gcc}"
    "$tmp/$fixture"
    count=$((count + 1))
done
reject_fixture unsupported_text L001-UNSUPPORTED 3
"$tmp/l001c" build "$root/tests/fixtures/m1/unsupported_effects.l001" \
    -o "$tmp/effect-declaration" --cc "${L001_TEST_CC:-gcc}"
"$tmp/effect-declaration"
count=$((count + 1))
reject_fixture unsupported_public_function L001-UNSUPPORTED 2

python3 - "$root/schemas/capabilities-v1.json" <<'PY'
import json
import sys

with open(sys.argv[1], encoding="utf-8") as stream:
    manifest = json.load(stream)
implemented = set(manifest["implemented"])
unsupported = set(manifest["unsupported"])
deferred = {
    "array_float_and_stable_sort",
    "ffi_owned_values_borrows_variadics_callbacks",
    "contracts", "formal_verification", "windows_target",
}
assert "array_owned_elements" in implemented
assert manifest["schema_version"] == 1
assert manifest["compiler_version"] == "0.1.0-m1"
assert {"local_scalar_inference", "control_flow_return_and_reachability_checks",
        "recursive_function_calls"} <= implemented
assert "cst_trivia_preserving_formatter" in implemented
assert "formatting" not in unsupported
assert "checked_symbol_callers_layout_inspection" in implemented
assert "versioned_preview_and_apply_declaration_replacement" in implemented
assert "hir_mir_c_emit_kinds" in implemented
assert {"named_copy_records", "nominal_record_identity",
        "ordered_record_field_evaluation"} <= implemented
assert {"nominal_copy_enums", "qualified_variant_construction",
        "exhaustive_enum_match_with_copy_payload_bindings",
        "tagged_union_enum_c_representation"} <= implemented
assert {"copy_option_result_instantiations", "expected_type_some_none_ok_err",
        "owned_sum_cleanup_hooks_reserved"} <= implemented
assert {"length_aware_refcounted_utf8_text", "noncopy_record_classification",
        "explicit_whole_value_moves", "branch_loop_move_availability"} <= implemented
assert {"nonescaping_parameter_and_call_borrows", "conservative_root_overlap_checks",
        "borrowed_record_field_reads_and_mutation"} <= implemented
assert {"mir_owned_moves_and_drop_flags", "reverse_scope_and_early_exit_cleanup",
        "owned_replacement_after_rhs", "text_and_record_drop_instrumentation",
        "text_clone_equality_concat_and_byte_len", "checked_utf8_runtime_conversion"} <= implemented
assert {"copy_element_arrays", "contextual_array_literals", "checked_array_indexing",
        "array_growth_reserve_clone", "array_index_assignment"} <= implemented
assert {"qualified_modules_and_imports", "module_private_public_visibility",
        "deterministic_module_discovery", "public_interface_hashes"} <= implemented
assert {"transitive_external_effect_checks", "hir_ffi_trust_boundaries",
        "local_effect_cost_summaries"} <= implemented
assert {"local_manifest_resolution", "deterministic_local_lock_data",
        "native_input_root_validation"} <= implemented
assert {"deterministic_c17_module_units", "collision_safe_module_symbols",
        "cross_module_c_prototypes"} <= implemented
assert manifest["verification"]["M2"] == "local_gcc_debug_release_matrix_passed_sanitizer_gate_pending"
assert manifest["verification"]["M2_sanitizer_gate"] == "pending_separate_verifier"
assert not implemented & unsupported
assert deferred <= unsupported
assert not implemented & deferred
assert manifest["verification"]["M1"] == "local_gcc_debug_release_passed"
assert manifest["verification"]["clang_lld_parity"] == "not_verified"
PY
count=$((count + 1))

echo 'M1 scalar GCC gate and bounded reference oracle passed'
echo "L001_CASES=$count"
