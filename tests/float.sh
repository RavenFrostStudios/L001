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

"$tmp/l001c" emit "$root/tests/fixtures/float/operations.l001" > "$tmp/generated.c"
for profile in debug release; do
    flags=(-O0)
    [[ "$profile" == release ]] && flags=(-O2)
    l001_native_cc -std=c17 "${flags[@]}" -fno-fast-math -fno-unsafe-math-optimizations \
        -ffp-contract=off -I "$tmp" "$root/tests/float_harness.c" -lm -o "$tmp/harness"
    output="$("$tmp/harness")"
    [[ "$output" =~ ^FLOAT_CASES=([1-9][0-9]*)$ ]] || {
        echo "floating harness did not count cases ($profile): $output" >&2
        exit 1
    }
    count=$((count + BASH_REMATCH[1]))
done

run_conversion() {
    local expected="$1" source="$2" profile executable status
    printf 'module convert;\n%s\n' "$source" > "$tmp/convert.l001"
    for profile in debug release sanitized; do
        executable="$tmp/convert-$profile"
        if [[ "$profile" == sanitized ]]; then
            l001_native_cc -std=c17 -O2 -fno-fast-math -ffp-contract=off \
                -fsanitize=undefined,float-cast-overflow -fno-sanitize-recover=all \
                "$tmp/convert-debug.c" -o "$executable"
        else
            local flags=()
            [[ "$profile" == release ]] && flags+=(--release)
            "$tmp/l001c" build "$tmp/convert.l001" -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        fi
        status=0
        "$executable" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        if [[ "$expected" == trap ]]; then
            [[ "$status" -eq 101 ]] && rg -q 'L001 runtime trap at source line [1-9]' "$tmp/stderr" || {
                echo "conversion ($profile): expected trap, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        else
            [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
                echo "conversion ($profile): expected $expected, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        fi
        count=$((count + 1))
    done
}

run_conversion 127 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_i8_or_trap(127.9)); }'
run_conversion 128 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_i8_or_trap(-128.0)); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_i8_or_trap(128.0)); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u8_or_trap(-0.5)); }'
run_conversion 0 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u8_or_trap(-0.0)); }'
run_conversion 255 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u8_or_trap(255.9)); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u8_or_trap(256.0)); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_i16_or_trap(32768.0)); }'
run_conversion 123 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_i16_or_trap(123.75)); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u16_or_trap(65536.0)); }'
run_conversion 123 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u16_or_trap(123.75)); }'
run_conversion 3 'fn main() -> I32 { return std.num.to_i32_or_trap(3.9); }'
run_conversion 253 'fn main() -> I32 { return std.num.to_i32_or_trap(-3.9); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(2147483648.0); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(-2147483649.0); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u32_or_trap(4294967296.0)); }'
run_conversion 123 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u32_or_trap(123.75)); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_i64_or_trap(9223372036854775808.0)); }'
run_conversion 123 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_i64_or_trap(123.75)); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u64_or_trap(18446744073709551616.0)); }'
run_conversion 123 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u64_or_trap(123.75)); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_usize_or_trap(18446744073709551616.0)); }'
run_conversion 123 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_usize_or_trap(123.75)); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(0.0 / 0.0); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(1.0 / 0.0); }'
run_conversion trap 'fn main() -> I32 { return std.num.to_i32_or_trap(-1.0 / 0.0); }'
run_conversion 3 'fn f() -> F32 { return 3.75; }
fn main() -> I32 { return std.num.to_i32_or_trap(f()); }'

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" > "$tmp/invalid.l001"
    "$tmp/l001c" check "$tmp/invalid.l001" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 1 ]] && rg -Fq "$fragment" "$tmp/stderr" &&
        [[ "$(<"$tmp/stderr")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected typed floating error: $fragment" >&2
        sed -n '1,5p' "$tmp/stderr" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'floating literal cannot have type I32' 'fn main() -> I32 { return 1.5; }'
expect_error 'implicit conversion from F32 to F64' 'fn narrow() -> F32 { return 1.0; }
fn wide() -> F64 { return narrow(); }
fn main() -> I32 { return 0; }'
expect_error 'implicit conversion from F64 to F32' 'fn wide() -> F64 { return 1.0; }
fn narrow() -> F32 { return wide(); }
fn main() -> I32 { return 0; }'
expect_error 'integer literal cannot have type F64' 'fn main() -> I32 { return std.num.to_i32_or_trap(1.5 + 1); }'
expect_error 'floating operator is unsupported' 'fn bad() -> F64 { return 3.0 % 2.0; }
fn main() -> I32 { return 0; }'
expect_error 'floating literal exceeds F32' 'fn bad() -> F32 { return 1e100; }
fn main() -> I32 { return 0; }'
expect_error 'implicit conversion from F64 to F32' 'fn small() -> F32 { return 1.0; }
fn large() -> F64 { return 2.0; }
fn bad() -> F32 { return small() + large(); }
fn main() -> I32 { return 0; }'
expect_error 'floating literal out of range' 'fn bad() -> F64 { return 1e5000; }
fn main() -> I32 { return 0; }'
expect_error 'conversion requires a numeric value' 'fn main() -> I32 { return std.num.to_i32_or_trap(true); }'

printf '#!/usr/bin/env bash\nprintf "%%s\\n" "$@" > "$L001_CC_LOG"\nsource "%s/tests/native_cc.sh"\nl001_native_cc "$@"\n' "$root" > "$tmp/cc-wrapper"
chmod +x "$tmp/cc-wrapper"
L001_CC_LOG="$tmp/cc-args" "$tmp/l001c" build "$root/tests/fixtures/float/operations.l001" \
    -o "$tmp/flag-probe" --cc "$tmp/cc-wrapper" --release
for flag in '-fno-fast-math' '-fno-unsafe-math-optimizations' '-ffp-contract=off'; do
    rg -Fxq -- "$flag" "$tmp/cc-args" || { echo "missing backend flag: $flag" >&2; exit 1; }
    count=$((count + 1))
done
if rg -q '^-(ffast-math|Ofast|funsafe-math-optimizations|fassociative-math|ffp-contract=(fast|on))$' "$tmp/cc-args"; then
    echo 'unsafe floating backend flag was emitted' >&2
    exit 1
fi
count=$((count + 1))

echo "floating semantics and backend flag checks passed"
echo "L001_CASES=$count"
