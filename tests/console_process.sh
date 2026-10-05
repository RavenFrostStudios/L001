#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
count=0

for profile in debug release; do
    flags=()
    [[ "$profile" == release ]] && flags+=(--release)
    "$tmp/l001c" build "$root/tests/fixtures/console_process/streams.l001" \
        -o "$tmp/streams-$profile" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    "$tmp/streams-$profile" >"$tmp/out" 2>"$tmp/err"
    printf '%s\n%s\n' '-42' '18446744073709551615' >"$tmp/expected-out"
    printf '\303\251\0Z\nQ\n' >>"$tmp/expected-out"
    printf '17\n23\nE\0R\n' >"$tmp/expected-err"
    cmp -s "$tmp/out" "$tmp/expected-out" &&
        cmp -s "$tmp/err" "$tmp/expected-err" || {
        echo "console streams ($profile): byte or newline mismatch" >&2
        exit 1
    }
    count=$((count + 1))

    mkdir -p "$tmp/project-$profile"
    cp -a "$root/tests/fixtures/console_process/project/." "$tmp/project-$profile/"
    "$tmp/l001c" run "$tmp/project-$profile" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}" -- \
        'alpha beta' 'é' >"$tmp/out" 2>"$tmp/err"
    printf '2\nalpha beta\n\303\251\n' >"$tmp/expected-out"
    printf 'run\0err\n' >"$tmp/expected-err"
    cmp -s "$tmp/out" "$tmp/expected-out" &&
        cmp -s "$tmp/err" "$tmp/expected-err" || {
        echo "manifest run argv/streams ($profile): mismatch" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))

    "$tmp/l001c" build "$root/tests/fixtures/console_process/process_args.l001" \
        -o "$tmp/process-$profile" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    "$tmp/process-$profile" 'alpha beta' 'é' '' >"$tmp/out" 2>"$tmp/err"
    printf '3\nalpha beta\n\303\251\n\n' >"$tmp/expected-out"
    cmp -s "$tmp/out" "$tmp/expected-out" && [[ ! -s "$tmp/err" ]] || {
        echo "process args ($profile): count, payload, or None mismatch" >&2
        exit 1
    }
    count=$((count + 1))

    "$tmp/l001c" build "$root/tests/fixtures/console_process/multi/src/main.l001" \
        -o "$tmp/multi-$profile" --cc "${L001_TEST_CC:-gcc}" "${flags[@]}"
    "$tmp/multi-$profile" 'module arg' >"$tmp/out" 2>"$tmp/err"
    printf '1\nmodule arg\n' >"$tmp/expected-out"
    cmp -s "$tmp/out" "$tmp/expected-out" && [[ ! -s "$tmp/err" ]] || {
        echo "module process args ($profile): mismatch" >&2
        exit 1
    }
    count=$((count + 1))
done

expect_error() {
    local fragment="$1" source="$2" status=0
    printf 'module invalid;\n%s\n' "$source" >"$tmp/invalid.l001"
    "$tmp/l001c" build "$tmp/invalid.l001" -o "$tmp/invalid-exe" --cc "${L001_TEST_CC:-gcc}" \
        >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 && ! -e "$tmp/invalid-exe" && ! -e "$tmp/invalid-exe.c" ]] &&
        rg -Fq "$fragment" "$tmp/err" &&
        [[ "$(<"$tmp/err")" =~ :[1-9][0-9]*:[1-9][0-9]*:[[:space:]]error ]] || {
        echo "expected console/process diagnostic: $fragment" >&2
        sed -n '1,8p' "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
}

expect_error "must declare 'io'" \
    'fn main() -> I32 { std.console.print_i64(1); return 0; }'
expect_error "must declare 'io'" \
    'fn main() -> I32 { let count = std.process.arg_count(); return 0; }'
expect_error 'console intrinsic requires one argument' \
    'fn main() -> I32 !{io} { std.console.print_i64(); return 0; }'
expect_error 'implicit conversion from I64 to USize' \
    'fn main() -> I32 !{io} { let index: I64 = 0; let item = std.process.arg(index); return 0; }'
expect_error 'unknown process intrinsic' \
    'fn main() -> I32 !{io} { std.process.not_real(); return 0; }'

echo 'console streams, process argv, and io-effect checks passed'
echo "L001_CASES=$count"
