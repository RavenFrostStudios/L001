#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

bash "$(dirname "$0")/build_compiler.sh" "$tmp/l001c"
count=0

expect_status() {
    local wanted="$1" status=0
    shift
    "$@" >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    if [[ "$status" -ne "$wanted" ]]; then
        printf 'wanted status %s, got %s: %s\n' "$wanted" "$status" "$*" >&2
        cat "$tmp/stdout" "$tmp/stderr" >&2
        exit 1
    fi
    count=$((count + 1))
}

(
    cd "$tmp"
    "$tmp/l001c" init demo >"$tmp/init-out" 2>"$tmp/init-err" || exit 1
)
[[ -f "$tmp/demo/l001.toml" && -f "$tmp/demo/src/main.l001" ]]
count=$((count + 1))
expect_status 2 "$tmp/l001c" init '../escape'
expect_status 2 "$tmp/l001c" init ''
(
    cd "$tmp"
    status=0
    "$tmp/l001c" init demo >"$tmp/stdout" 2>"$tmp/stderr" || status=$?
    [[ "$status" -eq 2 ]]
)
count=$((count + 1))

mv "$tmp/demo" "$tmp/space é"
project="$tmp/space é"
printf 'module main;\nfn main() -> I32 { panic("run executed"); }\n' > "$project/src/main.l001"
printf 'int native_probe(void) { return 3; }\n' > "$project/native source.c"
printf '\n[native]\nsources = ["native source.c"]\n' >> "$project/l001.toml"

expect_status 0 "$tmp/l001c" check "$project"
[[ ! -e "$project/build" ]]
count=$((count + 1))
expect_status 0 "$tmp/l001c" build "$project/l001.toml" --cc "${L001_TEST_CC:-gcc}"
artifact="$project/build/debug/demo"
[[ -x "$artifact" && -f "$artifact.c" && -f "$artifact.build.json" &&
   -f "$project/build/debug/l001.lock" ]]
python3 - "$artifact.build.json" "$project/build/debug/l001.lock" "$artifact" <<'PY'
import json, os, pathlib, sys, tomllib
meta = json.loads(pathlib.Path(sys.argv[1]).read_text())
with open(sys.argv[2], 'rb') as stream:
    lock = tomllib.load(stream)
assert meta['compiler_version'] == '0.1.0-m1'
cc = os.environ.get('L001_TEST_CC', 'gcc')
family = 'clang' if 'clang' in pathlib.Path(cc).name else 'gcc'
assert family in meta['backend_version'].lower()
assert meta['target'] == 'host' and meta['backend'] == 'c17'
assert meta['manifest_hash'] == lock['manifest_hash']
assert meta['entry_hash'] == lock['entry_hash']
assert lock['toolchain'].startswith(cc + ' ')
assert len(meta['source_hashes']) == 1
assert meta['native_input_hashes']['native source.c'] == lock['native_source'][0]['content_hash']
assert meta['artifact'] == sys.argv[3]
assert meta['generated_c'] == [sys.argv[3] + '.c']
assert '-std=c17' in meta['flags'] and '-fno-fast-math' in meta['flags']
assert str(pathlib.Path(sys.argv[3]).parents[2] / 'native source.c') in meta['flags']
PY
count=$((count + 1))
[[ ! -s "$tmp/stderr" ]]
count=$((count + 1))

expect_status 101 "$tmp/l001c" run "$project" --cc "${L001_TEST_CC:-gcc}" -- one 'two words'
rg -q '^L001 runtime trap at source line 2: run executed$' "$tmp/stderr"
python3 - "$artifact.run.json" <<'PY'
import json, pathlib, sys
run = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert run['status'] == 101 and not run['timed_out'] and not run['cancelled']
assert not run['stdout_truncated'] and not run['stderr_truncated']
PY
count=$((count + 1))

expect_status 0 "$tmp/l001c" doctor --cc "${L001_TEST_CC:-gcc}"
rg -q 'C17 compile/link: available' "$tmp/stdout"
count=$((count + 1))
expect_status 0 "$tmp/l001c" doctor "$project" --cc "${L001_TEST_CC:-gcc}"
rg -q '^project: demo$' "$tmp/stdout"
rg -q '^target: host$' "$tmp/stdout"
count=$((count + 1))
expect_status 2 "$tmp/l001c" doctor "$tmp/no-manifest" --cc "${L001_TEST_CC:-gcc}"
expect_status 3 "$tmp/l001c" doctor --cc "$tmp/missing-compiler"
rg -q 'tool unavailable' "$tmp/stderr"
count=$((count + 1))
expect_status 3 "$tmp/l001c" build "$project" --cc "$tmp/missing-compiler" -o "$tmp/failed"
[[ ! -e "$tmp/failed" && -f "$tmp/failed.c" ]]
count=$((count + 1))

printf '#!/bin/sh\nif [ "${1-}" = --version ]; then echo partial-cc-1; exit 0; fi\nwhile [ "${1-}" != -o ]; do shift; done\nshift\nprintf partial > "$1"\nexit 1\n' > "$tmp/partial-cc"
chmod +x "$tmp/partial-cc"
expect_status 3 "$tmp/l001c" build "$project" --cc "$tmp/partial-cc" -o "$tmp/partial"
[[ ! -e "$tmp/partial" && -f "$tmp/partial.c" &&
   "$(find "$tmp" -maxdepth 1 -name 'partial.partial-*' | wc -l)" -eq 0 ]]
count=$((count + 1))

printf '#!/bin/sh\nif [ "${1-}" = --version ]; then echo fake-cc-1; exit 0; fi\necho "SDK unavailable" >&2\nexit 1\n' > "$tmp/no-sdk"
chmod +x "$tmp/no-sdk"
expect_status 3 "$tmp/l001c" doctor --cc "$tmp/no-sdk"
rg -q 'SDK unavailable' "$tmp/stderr"
count=$((count + 1))

printf '#!/bin/sh\nif [ "${1-}" = --version ]; then echo noisy-cc-1; exit 0; fi\nfor arg do printf xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx >&2; done\nexit 1\n' > "$tmp/noisy-cc"
chmod +x "$tmp/noisy-cc"
expect_status 3 "$tmp/l001c" build "$project" --cc "$tmp/noisy-cc" -o "$tmp/noisy" --max-output-bytes 64
[[ ! -e "$tmp/noisy" && -f "$tmp/noisy.c" ]]
rg -q 'child stderr truncated' "$tmp/stderr"
[[ "$(wc -c < "$tmp/stderr")" -lt 500 ]]
count=$((count + 1))

printf '#!/bin/sh\nif [ "${1-}" = --version ]; then echo slow-cc-1; exit 0; fi\nsleep 5\n' > "$tmp/slow-cc"
chmod +x "$tmp/slow-cc"
expect_status 3 "$tmp/l001c" build "$project" --cc "$tmp/slow-cc" -o "$tmp/timeout" --timeout-ms 100
[[ ! -e "$tmp/timeout" && -f "$tmp/timeout.c" ]]
rg -q 'native toolchain timed out' "$tmp/stderr"
count=$((count + 1))

printf '#!/bin/sh\nif [ "${1-}" = --version ]; then echo slow-cc-1; exit 0; fi\ntouch "%s"\nsleep 5\n' "$tmp/cc-started" > "$tmp/cancellable-cc"
chmod +x "$tmp/cancellable-cc"
"$tmp/l001c" build "$project" --cc "$tmp/cancellable-cc" -o "$tmp/cancelled" \
    >"$tmp/cancel-out" 2>"$tmp/cancel-err" &
pid=$!
for attempt in {1..100}; do
    [[ -e "$tmp/cc-started" ]] && break
    sleep 0.05
done
[[ -e "$tmp/cc-started" ]]
kill -INT "$pid"
status=0
wait "$pid" || status=$?
[[ "$status" -eq 130 && ! -e "$tmp/cancelled" && -f "$tmp/cancelled.c" ]]
rg -q 'native toolchain cancelled' "$tmp/cancel-err"
count=$((count + 1))

printf '#!/bin/sh\nif [ "${1-}" = --version ]; then echo fake-cc-1; exit 0; fi\nwhile [ "${1-}" != -o ]; do shift; done\nshift\nprintf "#!/bin/sh\\nprintf out-stream\\nprintf err-stream >&2\\nexit 37\\n" > "$1"\nchmod +x "$1"\n' > "$tmp/fake-cc"
chmod +x "$tmp/fake-cc"
expect_status 37 "$tmp/l001c" run "$project" --cc "$tmp/fake-cc" -o "$tmp/fake-run"
[[ "$(cat "$tmp/stdout")" == 'out-stream' && "$(cat "$tmp/stderr")" == 'err-stream' ]]
python3 - "$tmp/fake-run.run.json" <<'PY'
import json, pathlib, sys
assert json.loads(pathlib.Path(sys.argv[1]).read_text())['status'] == 37
PY
count=$((count + 1))

printf '#!/bin/sh\nif [ "${1-}" = --version ]; then echo fake-cc-1; exit 0; fi\nwhile [ "${1-}" != -o ]; do shift; done\nshift\nprintf "#!/bin/sh\\nsleep 5\\n" > "$1"\nchmod +x "$1"\n' > "$tmp/slow-program-cc"
chmod +x "$tmp/slow-program-cc"
expect_status 124 "$tmp/l001c" run "$project" --cc "$tmp/slow-program-cc" \
    -o "$tmp/slow-program" --timeout-ms 100
rg -q 'program timed out' "$tmp/stderr"
python3 - "$tmp/slow-program.run.json" <<'PY'
import json, pathlib, sys
run = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert run['status'] == 124 and run['timed_out'] and not run['cancelled']
PY
count=$((count + 1))

printf '#!/bin/sh\nif [ "${1-}" = --version ]; then echo fake-cc-1; exit 0; fi\nwhile [ "${1-}" != -o ]; do shift; done\nshift\nprintf "#!/bin/sh\\ntouch \\\"%s\\\"\\nsleep 5\\n" > "$1"\nchmod +x "$1"\n' "$tmp/program-started" > "$tmp/cancellable-program-cc"
chmod +x "$tmp/cancellable-program-cc"
"$tmp/l001c" run "$project" --cc "$tmp/cancellable-program-cc" -o "$tmp/cancel-program" \
    >"$tmp/cancel-out" 2>"$tmp/cancel-err" &
pid=$!
for attempt in {1..100}; do
    [[ -e "$tmp/program-started" ]] && break
    sleep 0.05
done
[[ -e "$tmp/program-started" ]]
kill -INT "$pid"
status=0
wait "$pid" || status=$?
[[ "$status" -eq 130 ]]
rg -q 'program cancelled' "$tmp/cancel-err"
python3 - "$tmp/cancel-program.run.json" <<'PY'
import json, pathlib, sys
run = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert run['status'] == 130 and run['cancelled'] and not run['timed_out']
PY
count=$((count + 1))

expect_status 2 "$tmp/l001c" check "$tmp/no-manifest"
expect_status 2 "$tmp/l001c" build "$project" --timeout-ms 0

cp "$root/tests/fixtures/driver/banner-cc.sh" "$tmp/banner-cc"
chmod +x "$tmp/banner-cc"
cp -R "$root/tests/fixtures/console_process/project" "$tmp/banner-project"
L001_REAL_TEST_CC="${L001_TEST_CC:-gcc}" "$tmp/l001c" run "$tmp/banner-project" \
    --cc "$tmp/banner-cc" -o "$tmp/banner-program" -- 'alpha beta' 'é' \
    >"$tmp/banner-out" 2>"$tmp/banner-err"
printf '2\nalpha beta\n\303\251\n' >"$tmp/banner-expected"
cmp "$tmp/banner-out" "$tmp/banner-expected"
rg -q '^L001 fixture backend build log$' "$tmp/banner-err"
count=$((count + 1))
echo 'manifest CLI, process limits, cancellation, and status handling passed'
echo "L001_CASES=$count"
