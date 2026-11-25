#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cc="${L001_TEST_CC:-gcc}"
bash "$root/tests/build_compiler.sh" "$tmp/l001c"
count=0

# Prepare a directory containing both a valid UTF-8 file and a malformed non-UTF-8 entry.
bad_dir="$tmp/bad-utf8"
mkdir -p "$bad_dir"
printf 'ok' >"$bad_dir/aaa_valid.txt"
python3 -c 'import os, sys; open(os.path.join(os.fsencode(sys.argv[1]), b"zzz_\xff\xfe.bin"), "wb").write(b"x")' "$bad_dir"

# 1. Debug and release builds + full functional & edge-case checks.
for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    "$tmp/l001c" build "$root/tests/fixtures/std_fs_dir/ops.l001" \
        -o "$tmp/fs-dir-$profile" --cc "$cc" "${flags[@]}"
    work="$tmp/work-$profile"
    mkdir -p "$work"
    "$tmp/fs-dir-$profile" "$work" "$bad_dir" >"$tmp/out" 2>"$tmp/err"
    [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
        echo "std_fs_dir ($profile): unexpected output" >&2
        cat "$tmp/out" "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
done

# 2. Inspect cost: probe_kind has zero allocation/mutation; list_only records fs_list_dir allocation.
"$tmp/l001c" inspect cost std_fs_dir_ops.probe_kind \
    "$root/tests/fixtures/std_fs_dir/ops.l001" --json --max-items 16 >"$tmp/cost-probe.json"
"$tmp/l001c" inspect cost std_fs_dir_ops.list_only \
    "$root/tests/fixtures/std_fs_dir/ops.l001" --json --max-items 16 >"$tmp/cost-list.json"
python3 - "$tmp/cost-probe.json" "$tmp/cost-list.json" <<'PY'
import json, sys
probe = json.load(open(sys.argv[1], encoding="utf-8"))
assert probe["status"] == "ok", probe
probe_sites = probe["result"]["lowered_facts"]["sites"]
assert all(s["kind"] not in ("allocation", "mutation") for s in probe_sites), probe_sites
listed = json.load(open(sys.argv[2], encoding="utf-8"))
assert listed["status"] == "ok", listed
list_sites = listed["result"]["lowered_facts"]["sites"]
assert any(s["kind"] == "allocation" and s["operation"] == "fs_list_dir" for s in list_sites), list_sites
PY
count=$((count + 1))

# 3. Effect enforcement: all new std.fs ops require !{io}.
for snippet in \
    'fn main() -> I32 { let p: Text = "x"; let _b: Bool = std.fs.exists(&p); return 0; }' \
    'fn main() -> I32 { let p: Text = "x"; let _r = std.fs.mkdir_all(&p); return 0; }' \
    'fn main() -> I32 { let p: Text = "x"; let _r = std.fs.list_dir(&p); return 0; }'
do
    printf 'module bad_effect;\n%s\n' "$snippet" >"$tmp/bad.l001"
    status=0
    "$tmp/l001c" check "$tmp/bad.l001" >"$tmp/out" 2>"$tmp/err" || status=$?
    [[ "$status" -eq 1 ]] && rg -Fq "L001-EFFECT-002" "$tmp/err" || {
        echo "std_fs_dir: expected L001-EFFECT-002 for $snippet" >&2
        cat "$tmp/err" >&2
        exit 1
    }
    count=$((count + 1))
done

# 4. ASan/UBSan clean runs at -O0 and -O2 (including EILSEQ mid-directory cleanup).
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    "$tmp/l001c" emit "$root/tests/fixtures/std_fs_dir/ops.l001" --kind c >"$tmp/ops.c"
    for opt in -O0 -O2; do
        l001_native_cc -std=c17 "$opt" -g -fsanitize=address,undefined -fno-omit-frame-pointer \
            "$tmp/ops.c" -o "$tmp/fs-dir-san${opt}"
        work="$tmp/work-san${opt}"
        mkdir -p "$work"
        ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
            "$tmp/fs-dir-san${opt}" "$work" "$bad_dir" >"$tmp/out" 2>"$tmp/err"
        [[ ! -s "$tmp/out" && ! -s "$tmp/err" ]] || {
            echo "std_fs_dir sanitizer ($opt): unexpected output" >&2
            cat "$tmp/out" "$tmp/err" >&2
            exit 1
        }
        count=$((count + 1))
    done
fi

# 5. Formatter check.
"$tmp/l001c" fmt "$root/tests/fixtures/std_fs_dir/ops.l001" --check >/dev/null
count=$((count + 1))

echo "std.fs directory & metadata helpers (exists/is_file/is_dir/mkdir_all/list_dir), cost, effect, sanitizer, and formatter checks passed"
echo "L001_CASES=$count"
