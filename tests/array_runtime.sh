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
    for fixture in smoke empty growth copy_aggregates owned_record inferred ownership borrow_mut context temporary_index order discard; do
        binary="$tmp/$fixture-$profile"
        "$tmp/l001c" build "$root/tests/fixtures/array_runtime/$fixture.l001" \
            -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        "$binary" >"$tmp/out" 2>"$tmp/err"
        [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
            echo "Array $fixture ($profile): unexpected output" >&2
            exit 1
        }
        count=$((count + 1))

        if [[ "$fixture" == empty || "$fixture" == growth || "$fixture" == smoke ||
              "$fixture" == ownership || "$fixture" == temporary_index ||
              "$fixture" == discard ]]; then
            l001_native_cc -std=c17 "$optimize" -DL001_TEST_ARRAY_ALLOC_TRACE "$binary.c" -o "$tmp/traced"
            "$tmp/traced" >"$tmp/out" 2>"$tmp/err"
            case "$fixture" in
                empty) printf 'array_alloc:4\narray_free:4\n' >"$tmp/expected" ;;
                growth) printf 'array_alloc:4\narray_alloc:8\narray_alloc:16\narray_alloc:32\narray_alloc:64\narray_alloc:128\narray_alloc:2048\narray_free:2048\n' >"$tmp/expected" ;;
                smoke) printf 'array_alloc:4\narray_alloc:8\narray_alloc:32\narray_alloc:8\narray_free:8\narray_free:32\n' >"$tmp/expected" ;;
                ownership) printf 'array_alloc:4\narray_alloc:4\narray_free:4\narray_free:4\n' >"$tmp/expected" ;;
                temporary_index) printf 'array_alloc:4\narray_free:4\narray_alloc:4\narray_free:4\n' >"$tmp/expected" ;;
                discard) printf 'array_alloc:4\narray_alloc:4\narray_free:4\narray_alloc:4\narray_free:4\narray_free:4\n' >"$tmp/expected" ;;
            esac
            cmp -s "$tmp/expected" "$tmp/err" && [[ ! -s "$tmp/out" ]] || {
                echo "Array $fixture ($profile): allocation/drop trace mismatch" >&2
                exit 1
            }
            count=$((count + 1))
        fi
    done

    for fixture in oob_empty oob_full oob_write reserve_overflow; do
        binary="$tmp/$fixture-$profile"
        "$tmp/l001c" build "$root/tests/fixtures/array_runtime/$fixture.l001" \
            -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
        expected_status=101
        expected_message='L001 runtime trap at source line 4'
        if [[ "$fixture" == reserve_overflow ]]; then
            expected_status=102
            expected_message='L001 Array capacity overflow at source line 4'
        fi
        status=0
        "$binary" >"$tmp/out" 2>"$tmp/err" || status=$?
        [[ "$status" -eq "$expected_status" && ! -s "$tmp/out" &&
           "$(<"$tmp/err")" == "$expected_message" ]] || {
            echo "Array $fixture ($profile): wrong trap or source line ($status)" >&2
            sed -n '1,8p' "$tmp/err" >&2
            exit 1
        }
        count=$((count + 1))
    done

    binary="$tmp/oom-$profile"
    "$tmp/l001c" build "$root/tests/fixtures/array_runtime/oom.l001" \
        -o "$binary" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    l001_native_cc -std=c17 "$optimize" -DL001_TEST_ARRAY_FAIL_ALLOC "$binary.c" -o "$tmp/oom-fault"
    status=0
    "$tmp/oom-fault" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 102 && ! -s "$tmp/out" &&
       "$(<"$tmp/err")" == 'L001 Array out of memory at source line 4' ]] || {
        echo "Array OOM ($profile): wrong trap ($status)" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))

    for fixture in empty oob_empty smoke growth owned_record; do
        l001_native_cc -std=c17 "$optimize" -fsanitize=address,undefined -fno-omit-frame-pointer \
            "$tmp/$fixture-$profile.c" -o "$tmp/sanitized"
        status=0
        "$tmp/sanitized" >"$tmp/out" 2>"$tmp/err" || status=$?
        expected_status=0
        [[ "$fixture" == oob_empty ]] && expected_status=101
        [[ "$status" -eq "$expected_status" && ! -s "$tmp/out" ]] || {
            echo "Array sanitizer $fixture ($profile): exit $status" >&2
            sed -n '1,8p' "$tmp/err" >&2
            exit 1
        }
        if [[ "$fixture" == oob_empty ]]; then
            [[ "$(<"$tmp/err")" == 'L001 runtime trap at source line 4' ]] || exit 1
        else
            [[ ! -s "$tmp/err" ]] || exit 1
        fi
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
        echo "expected Array diagnostic: $fragment" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error 'borrow type cannot be stored in a generic payload' \
    'fn main() -> I32 { let values: Array<&Text> = []; return 0; }'
expect_error 'partial array moves are not supported' \
    'fn main() -> I32 { let values: Array<Text> = ["a"]; let item: Text = values[0]; return 0; }'
expect_error 'empty array requires Array<T> context' \
    'fn main() -> I32 { let values = []; return 0; }'
expect_error 'implicit conversion from Bool to I64' \
    'fn main() -> I32 { let values = [1, true]; return 0; }'
expect_error 'literal exceeds I8' \
    'fn main() -> I32 { let values: Array<I8> = [256]; return 0; }'
expect_error 'implicit conversion from I32 to USize' \
    'fn main() -> I32 { let values: Array<I32> = [1]; let index: I32 = 0; return values[index]; }'
expect_error 'indexing requires Array<T>' \
    'fn main() -> I32 { let value: I32 = 1; return value[0]; }'
expect_error "cannot assign to immutable 'values'" \
    'fn main() -> I32 { let values: Array<I32> = [1]; values[0] = 2; return 0; }'
expect_error 'mutable borrow requires an initialized mutable place' \
    'fn main() -> I32 { let values: Array<I32> = [1]; std.array.push(&mut values, 2); return 0; }'
expect_error 'implicit conversion from Text to I32' \
    'fn main() -> I32 { var values: Array<I32> = [1]; std.array.push(&mut values, "a"); return 0; }'
expect_error "use after move of 'values'" \
    'fn main() -> I32 { let values: Array<I32> = [1]; let moved: Array<I32> = move values; return values[0]; }'
expect_error 'unknown Array intrinsic' \
    'fn main() -> I32 { let values: Array<I32> = [1]; std.array.not_real(&values); return 0; }'

echo 'Array Copy layout, growth, clone, bounds, ownership, and sanitizer checks passed'
echo "L001_CASES=$count"
