#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

project_root="$(cd "$(dirname "$0")/.." && pwd)"
test_dir="$(mktemp -d)"
trap 'rm -rf "$test_dir"' EXIT

bash "$(dirname "$0")/build_compiler.sh" "$test_dir/l001c"
compiler="$test_dir/l001c"
count=0

for profile in debug release; do
    flags=()
    [[ "$profile" == release ]] && flags+=(--release)
    executable="$test_dir/scalars-$profile"
    "$compiler" build "$project_root/tests/fixtures/scalar/all_scalars.l001" \
        -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    "$executable"
    count=$((count + 1))
done

generated="$test_dir/scalars-debug.c"
for spec in \
    'int8_t i8_min' 'int16_t i16_min' 'int32_t i32_min' 'int64_t i64_min' \
    'uint8_t u8_max' 'uint16_t u16_max' 'uint32_t u32_max' \
    'uint64_t u64_max' 'size_t usize_max' '_Bool yes' 'uint8_t nothing'; do
    ctype="${spec% *}"
    name="${spec#* }"
    rg -q "^static $ctype l001_fn_$name\\(" "$generated"
    count=$((count + 1))
done
rg -q 'INT64_C\(42\)' "$generated"
count=$((count + 1))
rg -q 'INT8_C\(127\)' "$generated"
count=$((count + 1))

expect_error() {
    local fixture="$1" needle="$2" fragment="$3"
    local source="$project_root/tests/fixtures/scalar/$fixture.l001"
    local status=0 line column line_text start
    "$compiler" check "$source" >"$test_dir/stdout" 2>"$test_dir/stderr" || status=$?
    [[ "$status" -eq 1 ]] || { echo "$fixture: expected compiler error, got $status" >&2; exit 1; }
    [[ ! -s "$test_dir/stdout" ]]
    rg -Fq "$fragment" "$test_dir/stderr" || { echo "$fixture: wrong diagnostic" >&2; exit 1; }
    local message="$(<"$test_dir/stderr")"
    [[ "$message" =~ :([1-9][0-9]*):([1-9][0-9]*):[[:space:]]error ]] || {
        echo "$fixture: missing line/column span" >&2
        exit 1
    }
    line="${BASH_REMATCH[1]}"
    column="${BASH_REMATCH[2]}"
    line_text="$(sed -n "${line}p" "$source")"
    start=$((column - 1))
    [[ "${line_text:start:${#needle}}" == "$needle" ]] || {
        echo "$fixture: diagnostic does not point at '$needle'" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error range_i8 128 'literal exceeds I8'
expect_error range_i16 32768 'literal exceeds I16'
expect_error range_i32 2147483648 'literal exceeds I32'
expect_error range_i64 9223372036854775808 'literal exceeds I64'
expect_error range_u8 256 'literal exceeds U8'
expect_error range_u16 65536 'literal exceeds U16'
expect_error range_u32 4294967296 'literal exceeds U32'
expect_error range_u64 18446744073709551616 'integer literal is too large'
expect_error range_usize 18446744073709551616 'integer literal is too large'
expect_error range_negative -129 'negative literal exceeds I8'
expect_error negative_unsigned -1 "unary '-' requires a signed integer type"
expect_error implicit_widen_return 'small()' 'implicit conversion from I8 to I16'
expect_error implicit_widen_argument value 'implicit conversion from I8 to I16'
expect_error bool_mismatch 1 'integer literal cannot have type Bool'
expect_error unit_mismatch true 'implicit conversion from Bool to Unit'
expect_error ambiguous_array '[]' 'L001-TYPE-AMBIGUOUS'
expect_error ambiguous_none None 'L001-TYPE-AMBIGUOUS'
expect_error overload 'fn choose' "duplicate function 'choose'"
expect_error missing_result_type '{' "expected '->'"
expect_error missing_parameter_type ')' "expected ':'"
expect_error missing_return_value return 'return value required for I8'
expect_error invalid_main 'fn main' 'main must have signature'
expect_error local_range 256 'literal exceeds U8'
expect_error local_mismatch 1 'integer literal cannot have type Bool'
expect_error inferred_return_mismatch number 'implicit conversion from I64 to I8'

echo "scalar type and diagnostic checks passed"
echo "L001_CASES=$count"
