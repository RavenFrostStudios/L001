#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

bash "$(dirname "$0")/build_compiler.sh" "$tmp/l001c"
c++ -std=c++20 -O2 "$root/tests/integer_oracle.cpp" -o "$tmp/oracle"
count=0

run_binary() {
    local type="$1" bits="$2" sign="$3" op="$4" a="$5" b="$6"
    local expression expected status profile executable
    case "$op" in
        add) expression='a + b' ;; sub) expression='a - b' ;;
        mul) expression='a * b' ;; div) expression='a / b' ;;
        mod) expression='a % b' ;; neg) expression='-a' ;;
        shl) expression='a << b' ;; shr) expression='a >> b' ;;
        and) expression='a & b' ;; or) expression='a | b' ;;
        xor) expression='a ^ b' ;; not) expression='~a' ;;
        wrap_add) expression='std.num.wrapping_add(a, b)' ;;
        wrap_sub) expression='std.num.wrapping_sub(a, b)' ;;
        wrap_mul) expression='std.num.wrapping_mul(a, b)' ;;
        *) echo "unknown oracle operation: $op" >&2; exit 1 ;;
    esac
    expected="$("$tmp/oracle" "$bits" "$sign" "$op" "$a" "$b")"
    printf 'module probe;\nfn calc(a: %s, b: %s) -> %s { return %s; }\nfn main() -> I32 { return std.num.to_i32_or_trap(calc(%s, %s)); }\n' \
        "$type" "$type" "$type" "$expression" "$a" "$b" > "$tmp/probe.l001"
    for profile in debug release sanitized; do
        executable="$tmp/probe-$profile"
        if [[ "$profile" == sanitized ]]; then
            l001_native_cc -std=c17 -O2 -fsanitize=undefined,signed-integer-overflow,shift \
                -fno-sanitize-recover=all "$tmp/probe-debug.c" -o "$executable"
        else
            local flags=()
            [[ "$profile" == release ]] && flags+=(--release)
            "$tmp/l001c" build "$tmp/probe.l001" -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        fi
        status=0
        "$executable" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        if [[ "$expected" == trap ]]; then
            [[ "$status" -eq 101 ]] && rg -q 'L001 runtime trap at source line [23]' "$tmp/stderr" || {
                echo "$type $op $a $b ($profile): expected trap, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        else
            [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
                echo "$type $op $a $b ($profile): expected $expected, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        fi
        count=$((count + 1))
    done
}

run_source() {
    local expected="$1" source="$2" profile executable status
    printf 'module probe;\n%s\n' "$source" > "$tmp/custom.l001"
    for profile in debug release sanitized; do
        executable="$tmp/custom-$profile"
        if [[ "$profile" == sanitized ]]; then
            l001_native_cc -std=c17 -O2 -fsanitize=undefined,signed-integer-overflow,shift \
                -fno-sanitize-recover=all "$tmp/custom-debug.c" -o "$executable"
        else
            local flags=()
            [[ "$profile" == release ]] && flags+=(--release)
            "$tmp/l001c" build "$tmp/custom.l001" -o "$executable" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        fi
        status=0
        "$executable" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
        if [[ "$expected" == trap ]]; then
            [[ "$status" -eq 101 ]] && rg -q 'L001 runtime trap at source line [23]' "$tmp/stderr" || {
                echo "custom source ($profile): expected trap, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        else
            [[ "$status" -eq "$expected" && ! -s "$tmp/stderr" ]] || {
                echo "custom source ($profile): expected $expected, got $status" >&2
                sed -n '1,5p' "$tmp/stderr" >&2
                exit 1
            }
        fi
        count=$((count + 1))
    done
}

for spec in 'I8 8 -128 127' 'I16 16 -32768 32767' \
    'I32 32 -2147483648 2147483647' \
    'I64 64 -9223372036854775808 9223372036854775807'; do
    read -r type bits minimum maximum <<< "$spec"
    run_binary "$type" "$bits" signed add "$maximum" 1
    run_binary "$type" "$bits" signed sub "$minimum" 1
    run_binary "$type" "$bits" signed mul "$maximum" 2
    run_binary "$type" "$bits" signed neg "$minimum" 0
    run_binary "$type" "$bits" signed div "$minimum" -1
    run_binary "$type" "$bits" signed mod "$minimum" -1
    run_binary "$type" "$bits" signed div -7 3
    run_binary "$type" "$bits" signed mod -7 3
    run_binary "$type" "$bits" signed add 20 22
    run_binary "$type" "$bits" signed wrap_add "$maximum" 1
    run_binary "$type" "$bits" signed wrap_sub "$minimum" 1
    run_binary "$type" "$bits" signed wrap_mul "$maximum" 2
done

for spec in 'I8 -128 127' 'I16 -32768 32767' \
    'I32 -2147483648 2147483647' 'I64 -9223372036854775808 9223372036854775807'; do
    read -r type minimum maximum <<< "$spec"
    run_source 1 "fn calc(a: $type, b: $type) -> $type { return std.num.wrapping_add(a, b); }
fn main() -> I32 { return std.num.to_i32_or_trap(calc($maximum, 1) / $minimum); }"
    run_source 1 "fn calc(a: $type, b: $type) -> $type { return std.num.wrapping_sub(a, b); }
fn main() -> I32 { return std.num.to_i32_or_trap(calc($minimum, 1) / $maximum); }"
    run_source 0 "fn calc(a: $type, b: $type) -> $type { return std.num.wrapping_mul(a, b); }
fn main() -> I32 { return std.num.to_i32_or_trap(calc($maximum, 2) + 2); }"
done

for spec in 'U8 8 255' 'U16 16 65535' 'U32 32 4294967295' \
    'U64 64 18446744073709551615' 'USize 64 18446744073709551615'; do
    read -r type bits maximum <<< "$spec"
    run_binary "$type" "$bits" unsigned add "$maximum" 1
    run_binary "$type" "$bits" unsigned sub 0 1
    run_binary "$type" "$bits" unsigned mul "$maximum" 2
    run_binary "$type" "$bits" unsigned neg 0 0
    run_binary "$type" "$bits" unsigned neg 1 0
    run_binary "$type" "$bits" unsigned div 1 0
    run_binary "$type" "$bits" unsigned mod 1 0
    run_binary "$type" "$bits" unsigned shl 1 "$bits"
    run_binary "$type" "$bits" unsigned shr 1 "$bits"
    run_binary "$type" "$bits" unsigned shl 1 2
    run_binary "$type" "$bits" unsigned shr 8 2
    run_binary "$type" "$bits" unsigned and 7 3
    run_binary "$type" "$bits" unsigned or 4 3
    run_binary "$type" "$bits" unsigned xor 7 3
    run_binary "$type" "$bits" unsigned not 0 0
    run_binary "$type" "$bits" unsigned wrap_add "$maximum" 1
    run_binary "$type" "$bits" unsigned wrap_sub 0 1
    run_binary "$type" "$bits" unsigned wrap_mul "$maximum" 2
done

for spec in 'U8 255' 'U16 65535' 'U32 4294967295' \
    'U64 18446744073709551615' 'USize 18446744073709551615'; do
    read -r type maximum <<< "$spec"
    run_source 255 "fn calc(a: $type, b: $type) -> $type { return std.num.wrapping_sub(a, b); }
fn main() -> I32 { return std.num.to_i32_or_trap(calc(0, 1) & 255); }"
    run_source 254 "fn calc(a: $type, b: $type) -> $type { return std.num.wrapping_mul(a, b); }
fn main() -> I32 { return std.num.to_i32_or_trap(calc($maximum, 2) & 255); }"
done

run_source 1 'fn calc(a: U64, b: U64) -> U64 { return a << b; }
fn main() -> I32 { return std.num.to_i32_or_trap(calc(1, 63) >> 63); }'
run_source 127 'fn main() -> I32 { return std.num.to_i32_or_trap(127); }'
run_source trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_i8_or_trap(128)); }'
run_source trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u8_or_trap(-1)); }'
run_source trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u8_or_trap(256)); }'
run_source trap 'fn source() -> U64 { return 18446744073709551615; }
fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_i64_or_trap(source())); }'
run_source trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_u64_or_trap(-1)); }'
run_source trap 'fn main() -> I32 { return std.num.to_i32_or_trap(std.num.to_usize_or_trap(-1)); }'
run_source trap 'fn main() -> I32 { return std.num.to_i32_or_trap(2147483648); }'

printf 'module probe;\nfn main() -> I32 { return -1 & 1; }\n' > "$tmp/invalid.l001"
status=0
"$tmp/l001c" check "$tmp/invalid.l001" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
[[ "$status" -eq 1 ]] && rg -q 'bitwise and shift operators require unsigned integers' "$tmp/stderr" || {
    echo 'signed bitwise expression was not rejected' >&2
    exit 1
}
count=$((count + 1))

echo "integer boundary and sanitizer checks passed"
echo "L001_CASES=$count"
