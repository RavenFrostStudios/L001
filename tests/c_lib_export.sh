#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cc="${L001_TEST_CC:-gcc}"
count=0

bash "$root/tests/build_compiler.sh" "$tmp/l001c"
fixtures="$root/tests/fixtures/c_lib_export"

# 1. Single-file shared & static C libraries in debug and release + reentrant pthread calls.
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi

    "$tmp/l001c" build "$fixtures/single.l001" --c-lib shared -o "$tmp/libsingle-$profile.so" \
        --cc "$cc" "${flags[@]}"
    [[ -f "$tmp/libsingle-$profile.so" && -f "$tmp/libsingle-$profile.so.h" ]]
    cp "$tmp/libsingle-$profile.so.h" "$tmp/single_lib.h"
    l001_native_cc -std=c17 -O2 -Wall -Wextra -Wpedantic -Werror -pthread \
        -I"$tmp" "$fixtures/host_single.c" "$tmp/libsingle-$profile.so" \
        -Wl,-rpath,"$tmp" -lm -o "$tmp/host-single-shared-$profile"
    "$tmp/host-single-shared-$profile"
    count=$((count + 1))

    "$tmp/l001c" build "$fixtures/single.l001" --c-lib static -o "$tmp/libsingle-$profile.a" \
        --cc "$cc" "${flags[@]}"
    [[ -f "$tmp/libsingle-$profile.a" && -f "$tmp/libsingle-$profile.a.h" ]]
    cp "$tmp/libsingle-$profile.a.h" "$tmp/single_lib.h"
    l001_native_cc -std=c17 -O2 -Wall -Wextra -Wpedantic -Werror -pthread \
        -I"$tmp" "$fixtures/host_single.c" "$tmp/libsingle-$profile.a" \
        -lm -o "$tmp/host-single-static-$profile"
    "$tmp/host-single-static-$profile"
    count=$((count + 1))

    # Multi-module shared & static C libraries with public record typedefs.
    "$tmp/l001c" build "$fixtures/multi" --c-lib shared -o "$tmp/libmulti-$profile.so" \
        --cc "$cc" "${flags[@]}"
    [[ -f "$tmp/libmulti-$profile.so" && -f "$tmp/libmulti-$profile.so.h" ]]
    cp "$tmp/libmulti-$profile.so.h" "$tmp/multi_lib.h"
    l001_native_cc -std=c17 -O2 -Wall -Wextra -Wpedantic -Werror \
        -I"$tmp" "$fixtures/host_multi.c" "$tmp/libmulti-$profile.so" \
        -Wl,-rpath,"$tmp" -o "$tmp/host-multi-shared-$profile"
    "$tmp/host-multi-shared-$profile"
    count=$((count + 1))

    "$tmp/l001c" build "$fixtures/multi" --c-lib static -o "$tmp/libmulti-$profile.a" \
        --cc "$cc" "${flags[@]}"
    [[ -f "$tmp/libmulti-$profile.a" && -f "$tmp/libmulti-$profile.a.h" ]]
    cp "$tmp/libmulti-$profile.a.h" "$tmp/multi_lib.h"
    l001_native_cc -std=c17 -O2 -Wall -Wextra -Wpedantic -Werror \
        -I"$tmp" "$fixtures/host_multi.c" "$tmp/libmulti-$profile.a" \
        -o "$tmp/host-multi-static-$profile"
    "$tmp/host-multi-static-$profile"
    count=$((count + 1))
done

# 2. Verify ELF shared library dynamic symbol visibility hides internal l001_* symbols.
if command -v nm >/dev/null 2>&1; then
    nm -D --defined-only "$tmp/libsingle-release.so" >"$tmp/syms.txt"
    rg -q ' T l001_demo_add$' "$tmp/syms.txt"
    rg -q ' T l001_demo_tensor_dot$' "$tmp/syms.txt"
    if rg -q 'l001_fn_|l001_tensor_|l001_process_argc' "$tmp/syms.txt"; then
        echo "unexpected internal symbol exported in shared library:" >&2
        cat "$tmp/syms.txt" >&2
        exit 1
    fi
    count=$((count + 1))
fi

# 3. Verify emit --kind c-lib (no main) and emit --kind c-header (strict C17 header).
"$tmp/l001c" emit "$fixtures/single.l001" --kind c-lib >"$tmp/emitted_lib.c"
if rg -q '^int main\(' "$tmp/emitted_lib.c"; then
    echo "emit --kind c-lib must not emit int main(" >&2
    exit 1
fi
rg -Fq 'l001_demo_add(' "$tmp/emitted_lib.c"
"$tmp/l001c" emit "$fixtures/single.l001" --kind c-header >"$tmp/emitted_hdr.h"
printf '#include "emitted_hdr.h"\nint l001_hdr_ok(void) { return 0; }\n' >"$tmp/hdr_probe.c"
l001_native_cc -std=c17 -O2 -Wall -Wextra -Wpedantic -Werror -I"$tmp" -c "$tmp/hdr_probe.c" -o "$tmp/hdr_probe.o"
count=$((count + 2))

# 4. ASan/UBSan leak and UB verification at -O0 and -O2 on emitted c-lib + host caller.
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    cp "$tmp/emitted_hdr.h" "$tmp/single_lib.h"
    for opt in -O0 -O2; do
        "$cc" -std=c17 "$opt" -g -fsanitize=address,undefined -pthread \
            -I"$tmp" "$fixtures/host_single.c" "$tmp/emitted_lib.c" -lm -o "$tmp/asan-single$opt"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/asan-single$opt"
        count=$((count + 1))
    done
fi

# 5. Negative compile and CLI rejections.
expect_err() {
    local expected_status="$1" needle="$2"
    shift 2
    local status=0
    "$@" >"$tmp/neg.out" 2>"$tmp/neg.err" || status=$?
    [[ "$status" -eq "$expected_status" ]]
    rg -Fq -- "$needle" "$tmp/neg.err"
    count=$((count + 1))
}

printf 'module no_exports;\nfn helper(x: I64) -> I64 { return x + 1; }\n' >"$tmp/no_exports.l001"
expect_err 1 "L001-CHECK-001" "$tmp/l001c" build "$tmp/no_exports.l001" --c-lib shared -o "$tmp/noexp.so" --cc "$cc"

printf 'module bad_mut;\nexport "C" fn mutate(a: &mut Array<U8>) -> I32 { return 0; }\n' >"$tmp/bad_mut.l001"
expect_err 1 "L001-FFI-001" "$tmp/l001c" build "$tmp/bad_mut.l001" --c-lib shared -o "$tmp/badmut.so" --cc "$cc"

printf 'module bad_owned;\nexport "C" fn take_text(t: Text) -> I32 { return 0; }\n' >"$tmp/bad_owned.l001"
expect_err 1 "L001-FFI-001" "$tmp/l001c" build "$tmp/bad_owned.l001" --c-lib shared -o "$tmp/badown.so" --cc "$cc"

printf 'module bad_pub;\npub export "C" fn f() -> I32 { return 0; }\n' >"$tmp/bad_pub.l001"
expect_err 1 "L001-SYN-005" "$tmp/l001c" build "$tmp/bad_pub.l001" --c-lib shared -o "$tmp/badpub.so" --cc "$cc"

printf 'module bad_name;\nexport "C" fn main() -> I32 { return 0; }\n' >"$tmp/bad_main.l001"
expect_err 1 "main must have signature" "$tmp/l001c" build "$tmp/bad_main.l001" --c-lib shared -o "$tmp/badmain.so" --cc "$cc"

expect_err 2 "--c-lib requires shared or static" "$tmp/l001c" build "$fixtures/single.l001" --c-lib bogus -o "$tmp/bogus" --cc "$cc"
expect_err 2 "--c-lib cannot be combined with --library" "$tmp/l001c" build "$fixtures/single.l001" --c-lib shared --library -o "$tmp/both" --cc "$cc"

# 6. Formatter check on fixtures.
"$tmp/l001c" fmt "$fixtures/single.l001" --check
"$tmp/l001c" fmt "$fixtures/multi/src/math.l001" --check
"$tmp/l001c" fmt "$fixtures/multi/src/main.l001" --check
count=$((count + 3))

echo 'export "C" fn shared/static C17 library emission, public headers, reentrancy, visibility, sanitizers, and rejections passed'
echo "L001_CASES=$count"
