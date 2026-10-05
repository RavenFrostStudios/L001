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

for profile in debug release; do
    flags=()
    optimize=-O0
    if [[ "$profile" == release ]]; then flags+=(--release); optimize=-O2; fi
    for fixture in unicode_nul lifetime temporary record_lifetime equal_bytes nested_concat; do
        binary="$tmp/$fixture-$profile"
        "$tmp/l001c" build "$root/tests/fixtures/text_runtime/$fixture.l001" \
            -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        "$binary" >"$tmp/out" 2>"$tmp/err"
        [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
            echo "Text $fixture ($profile): unexpected output" >&2
            exit 1
        }
        count=$((count + 1))

        if [[ "$fixture" == unicode_nul ]]; then
            l001_native_cc -std=c17 "$optimize" -DL001_TEST_TEXT_ALLOC_TRACE "$binary.c" -o "$tmp/immortal"
            "$tmp/immortal" >"$tmp/out" 2>"$tmp/err"
            [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
                echo "Text literal clone ($profile): unexpected allocation" >&2
                exit 1
            }
            count=$((count + 1))
        fi

        if [[ "$fixture" == lifetime || "$fixture" == temporary || "$fixture" == record_lifetime ||
              "$fixture" == nested_concat ]]; then
            l001_native_cc -std=c17 "$optimize" -DL001_TEST_DROP_TRACE \
                -DL001_TEST_TEXT_ALLOC_TRACE "$binary.c" -o "$tmp/traced"
            "$tmp/traced" >"$tmp/out" 2>"$tmp/err"
            if [[ "$fixture" == lifetime ]]; then
                printf 'alloc:4\ndrop:a\0\303\251\ndrop:a\0\303\251\nfree:4\ndrop:\303\251\ndrop:a\0\n' >"$tmp/expected"
            elif [[ "$fixture" == temporary ]]; then
                printf 'alloc:3\ndrop:\ndrop:\303\251\0\ndrop:\303\251\0\ndrop:\303\251\0\nfree:3\n' >"$tmp/expected"
            elif [[ "$fixture" == record_lifetime ]]; then
                printf 'alloc:2\ndrop:x\ndrop:y\ndrop:xy\ndrop:xy\nfree:2\n' >"$tmp/expected"
            else
                printf 'alloc:2\ndrop:a\ndrop:b\nalloc:3\ndrop:ab\nfree:2\ndrop:c\ndrop:abc\nfree:3\n' >"$tmp/expected"
            fi
            cmp -s "$tmp/expected" "$tmp/err" && [[ ! -s "$tmp/out" ]] || {
                echo "Text $fixture ($profile): lifetime/allocation trace mismatch" >&2
                exit 1
            }
            count=$((count + 1))
        fi
    done

    generated="$tmp/lifetime-$profile.c"
    for fault in oom refcount; do
        fault_define=-DL001_TEST_TEXT_FAIL_ALLOC
        fault_message='Text out of memory at source line 9'
        if [[ "$fault" == refcount ]]; then
            fault_define=-DL001_TEST_TEXT_REFCOUNT_MAX=1
            fault_message='Text refcount overflow at source line 4'
        fi
        l001_native_cc -std=c17 "$optimize" "$fault_define" "$generated" -o "$tmp/fault"
        status=0
        "$tmp/fault" >"$tmp/out" 2>"$tmp/err" || status=$?
        [[ "$status" -eq 102 && ! -s "$tmp/out" ]] &&
            rg -Fq "$fault_message" "$tmp/err" || {
            echo "Text $fault source trap ($profile) failed: exit $status" >&2
            sed -n '1,8p' "$tmp/err" >&2
            exit 1
        }
        count=$((count + 1))
    done

    for probe in {1..9}; do
        extra=()
        expected_status=101
        expected_message='runtime trap at source line 7'
        if [[ "$probe" == 6 ]]; then
            expected_status=102
            expected_message='Text allocation overflow at source line 7'
        elif [[ "$probe" == 7 ]]; then
            extra+=(-DL001_TEST_TEXT_REFCOUNT_MAX=1)
            expected_status=102
            expected_message='Text refcount overflow at source line 7'
        elif [[ "$probe" == 8 ]]; then
            extra+=(-DL001_TEST_TEXT_FAIL_ALLOC)
            expected_status=102
            expected_message='Text out of memory at source line 7'
        elif [[ "$probe" == 9 ]]; then
            expected_status=102
            expected_message='Text allocation overflow at source line 7'
        elif [[ "$probe" == 5 ]]; then
            expected_status=0
            expected_message=''
        fi
        l001_native_cc -std=c17 "$optimize" "-DL001_GENERATED_C=\"$generated\"" \
            "-DL001_TEXT_PROBE=$probe" "${extra[@]}" \
            "$root/tests/fixtures/text_runtime/runtime_probe.c" -o "$tmp/probe"
        status=0
        "$tmp/probe" >"$tmp/out" 2>"$tmp/err" || status=$?
        [[ "$status" -eq "$expected_status" && ! -s "$tmp/out" ]] &&
            { [[ -z "$expected_message" && ! -s "$tmp/err" ]] ||
              { [[ -n "$expected_message" ]] && rg -Fq "$expected_message" "$tmp/err"; }; } || {
            echo "Text runtime probe $probe ($profile) failed: exit $status" >&2
            sed -n '1,8p' "$tmp/err" >&2
            exit 1
        }
        count=$((count + 1))
    done
done

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" >"$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" &&
        [[ "$(<"$tmp/err")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected Text diagnostic: $fragment" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'Text intrinsic argument count mismatch' \
    'fn main() -> I32 { let x: Text = "a"; let y: Text = std.text.clone(&x, &x); return 0; }'
expect_error 'borrow mutability does not match parameter' \
    'fn main() -> I32 { var x: Text = "a"; let y: Text = std.text.clone(&mut x); return 0; }'
expect_error 'implicit conversion from Text to &Text' \
    'fn main() -> I32 { let x: Text = "a"; let y: Text = std.text.clone(x); return 0; }'
expect_error 'unknown Text intrinsic' \
    'fn main() -> I32 { let x: Text = "a"; let y: Text = std.text.not_real(&x); return 0; }'

echo 'Text Unicode, NUL, retain, allocation, trap, and ownership checks passed'
echo "L001_CASES=$count"
