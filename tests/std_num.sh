#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$(dirname "$0")/build_compiler.sh" "$tmp/l001c"
count=0

run_ok() {
    local source="$1" profile status
    printf 'module numeric;\n%s\n' "$source" > "$tmp/probe.l001"
    for profile in debug release; do
        local flags=()
        [[ "$profile" == release ]] && flags+=(--release)
        "$tmp/l001c" build "$tmp/probe.l001" -o "$tmp/probe-$profile" \
            --cc "${L001_TEST_CC:-gcc}" "${flags[@]}" >"$tmp/build-out" 2>"$tmp/build-err" || {
            cat "$tmp/build-err" >&2
            exit 1
        }
        status=0
        "$tmp/probe-$profile" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        [[ "$status" -eq 0 && ! -s "$tmp/stderr" ]] || {
            echo "std.num ($profile): wanted success, got $status" >&2
            printf '%s\n' "$source" >&2
            cat "$tmp/stderr" >&2
            exit 1
        }
        count=$((count + 1))
    done
}

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module numeric;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" check "$tmp/invalid.l001" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 ]] && rg -Fq "$fragment" "$tmp/stderr" &&
        rg -q ':[1-9][0-9]*:[1-9][0-9]*: error:' "$tmp/stderr" || {
        echo "expected numeric diagnostic: $fragment" >&2
        cat "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

"$tmp/l001c" build "$root/tests/fixtures/std_num/smoke.l001" \
    -o "$tmp/smoke" --cc "${L001_TEST_CC:-gcc}"
"$tmp/smoke"
count=$((count + 1))
"$tmp/l001c" check "$root/tests/fixtures/std_num/costs.l001" \
    --dump-hir >"$tmp/costs.hir"
for name in parse convert wrap; do
    rg -q "function @.* $name .*local_allocates=0 local_mutates=0 local_traps=0" \
        "$tmp/costs.hir"
    count=$((count + 1))
done
rg -q 'function @.* render .*local_allocates=1 local_mutates=0 local_traps=1' \
    "$tmp/costs.hir"
count=$((count + 1))

parse_ok() {
    local suffix="$1" type="$2" text="$3" wanted="$4"
    run_ok "fn main() -> I32 {
    let input: Text = \"$text\";
    let outcome: Result<$type, NumericError> = std.num.parse_$suffix(&input);
    match outcome {
        Ok(value) => { if value == $wanted { return 0; } return 1; },
        Err(_) => { return 2; },
    }
}"
}

parse_error() {
    local suffix="$1" text="$2" error="$3"
    run_ok "fn main() -> I32 {
    let input: Text = \"$text\";
    let outcome = std.num.parse_$suffix(&input);
    match outcome {
        Ok(_) => { return 1; },
        Err(reason) => {
            match reason {
                NumericError.$error => { return 0; },
                _ => { return 2; },
            }
        },
    }
}"
}

while read -r suffix type minimum maximum; do
    parse_ok "$suffix" "$type" "$minimum" "$minimum"
    parse_ok "$suffix" "$type" "$maximum" "$maximum"
done <<'CASES'
i8 I8 -128 127
i16 I16 -32768 32767
i32 I32 -2147483648 2147483647
i64 I64 -9223372036854775808 9223372036854775807
u8 U8 0 255
u16 U16 0 65535
u32 U32 0 4294967295
u64 U64 0 18446744073709551615
usize USize 0 18446744073709551615
CASES
parse_ok i32 I32 +17 17
parse_ok i32 I32 0007 7
run_ok 'fn main() -> I32 {
    match std.num.parse_i32(&"7") {
        Ok(value) => { if value == 7 { return 0; } return 1; },
        Err(_) => { return 2; },
    }
}'

for text in '' ' ' '12x' '1_0' '0x10' 'é' '1\0'; do
    parse_error i32 "$text" InvalidFormat
done
parse_error i8 128 OutOfRange
parse_error i8 -129 OutOfRange
parse_error i64 9223372036854775808 OutOfRange
parse_error i64 -9223372036854775809 OutOfRange
parse_error u8 256 OutOfRange
parse_error u64 18446744073709551616 OutOfRange
parse_error u8 -1 OutOfRange
parse_error u8 -0 OutOfRange
parse_error u64 -1 OutOfRange
parse_error i32 999999999999999999999999999999999x InvalidFormat

convert_ok() {
    local source_type="$1" value="$2" target="$3" wanted="$4"
    run_ok "fn main() -> I32 {
    let input: $source_type = $value;
    let outcome = std.num.to_$target(input);
    match outcome {
        Ok(number) => { if number == $wanted { return 0; } return 1; },
        Err(_) => { return 2; },
    }
}"
}

convert_error() {
    local source_type="$1" value="$2" target="$3" error="$4"
    run_ok "fn main() -> I32 {
    let input: $source_type = $value;
    let outcome = std.num.to_$target(input);
    match outcome {
        Ok(_) => { return 1; },
        Err(reason) => {
            match reason {
                NumericError.$error => { return 0; },
                _ => { return 2; },
            }
        },
    }
}"
}

convert_ok I8 -128 i64 -128
for target in i8 i16 i32 i64 u8 u16 u32 u64 usize; do
    convert_ok I64 42 "$target" 42
done
convert_ok U64 18446744073709551615 u64 18446744073709551615
convert_ok F64 -3.9 i32 -3
convert_ok F64 255.9 u8 255
convert_ok F64 -128.0 i8 -128
convert_ok F64 -127.9 i8 -127
convert_error I64 300 i8 OutOfRange
convert_error I64 -1 u64 OutOfRange
convert_error U64 18446744073709551615 i64 OutOfRange
convert_error F64 -0.5 u8 OutOfRange
convert_error F64 256.0 u8 OutOfRange
convert_error F64 -129.0 i8 OutOfRange
convert_error F64 2147483648.0 i32 OutOfRange
convert_error F64 '0.0 / 0.0' i32 NonFinite
convert_error F64 '1.0 / 0.0' i32 NonFinite
convert_error F32 '-1.0 / 0.0' u32 NonFinite
run_ok 'fn convert(value: I64) -> Result<I32, NumericError> {
    let narrowed: I32 = std.num.to_i32(value)?;
    return Ok(narrowed);
}
fn main() -> I32 {
    match convert(2147483648) {
        Ok(_) => { return 1; },
        Err(error) => {
            match error {
                NumericError.OutOfRange => { return 0; },
                _ => { return 2; },
            }
        },
    }
}'

"$tmp/l001c" build "$root/tests/fixtures/std_num/sanitized.l001" \
    -o "$tmp/sanitized-source" --cc "${L001_TEST_CC:-gcc}"
l001_native_cc -std=c17 -O2 -fno-fast-math -ffp-contract=off \
    -fsanitize=undefined,float-cast-overflow -fno-sanitize-recover=all \
    "$tmp/sanitized-source.c" -o "$tmp/sanitized"
"$tmp/sanitized" >"$tmp/stdout" 2>"$tmp/stderr"
[[ ! -s "$tmp/stderr" ]]
count=$((count + 1))

format_ok() {
    local suffix="$1" value="$2" wanted="$3"
    run_ok "fn main() -> I32 {
    let formatted: Text = std.num.format_$suffix($value);
    if std.text.equals(&formatted, &\"$wanted\") { return 0; }
    return 1;
}"
}

format_ok i8 -128 -128
format_ok i16 -32768 -32768
format_ok i32 -2147483648 -2147483648
format_ok i64 -9223372036854775808 -9223372036854775808
format_ok u8 255 255
format_ok u16 65535 65535
format_ok u32 4294967295 4294967295
format_ok u64 18446744073709551615 18446744073709551615
format_ok usize 18446744073709551615 18446744073709551615
format_ok f32 1.5 1.5
format_ok f64 -0.0 -0
format_ok f64 '1.0 / 0.0' inf

run_ok 'fn main() -> I32 {
    let wrapped: I8 = std.num.wrapping_add(127, 1);
    if wrapped == -128 { return 0; } return 1;
}'
run_ok 'fn main() -> I32 {
    let wrapped: U64 = std.num.wrapping_add(18446744073709551615, 1);
    if wrapped == 0 { return 0; } return 1;
}'
run_ok 'fn main() -> I32 {
    let wrapped: U8 = std.num.wrapping_sub(0, 1);
    if wrapped == 255 { return 0; } return 1;
}'

expect_error 'implicit conversion' 'fn main() -> I32 { let value: I8 = 1; let wider: I16 = value; return 0; }'
expect_error 'conversion requires a numeric value' 'fn main() -> I32 { let value = std.num.to_i32(true); return 0; }'
expect_error 'literal exceeds I8' 'fn main() -> I32 { let text = std.num.format_i8(300); return 0; }'
expect_error 'implicit conversion' 'fn main() -> I32 { let value: I32 = std.num.to_i32(1); return value; }'
expect_error 'unknown numeric intrinsic' 'fn main() -> I32 { let value = std.num.parse_i128(&"1"); return 0; }'
expect_error 'numeric parser requires one Text argument' 'fn main() -> I32 { let value = std.num.parse_i32(); return 0; }'
expect_error 'implicit conversion' 'fn main() -> I32 { let value = std.num.parse_i32("1"); return 0; }'
expect_error 'NumericError is a reserved standard type' 'enum NumericError { Other }
fn main() -> I32 { return 0; }'

echo 'std.num parsing, Result conversions, formatting, wrapping, and type errors passed'
echo "L001_CASES=$count"
