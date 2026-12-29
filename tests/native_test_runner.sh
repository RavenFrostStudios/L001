#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cc="${L001_TEST_CC:-gcc}"
count=0

bash "$root/tests/build_compiler.sh" "$tmp/l001c"

# 1. Single-file test execution (debug & release), std.assert, filtering, JSON report, and isolation on failure.
cat >"$tmp/single.l001" <<'L001'
module demo;

fn add(a: I64, b: I64) -> I64 {
    return a + b;
}

test "add works" {
    let sum: I64 = add(20, 22);
    std.assert(sum == 42, &"expected 42");
}

test "dynamic assert message" {
    let msg: Text = std.text.concat(&"val=", &std.num.format_i64(7));
    std.assert(std.text.equals(&msg, &"val=7"), &msg);
}

test "io allowed when declared" !{ io } {
    std.console.print_text(&"test io ok");
    std.assert(true, &"ok");
}

fn main() -> I32 {
    return 0;
}
L001

for profile in debug release; do
    flags=()
    if [[ "$profile" == release ]]; then flags+=(--release); fi
    out="$("$tmp/l001c" test "$tmp/single.l001" --cc "$cc" "${flags[@]}" --json)"
    python3 - "$out" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
assert d["status"] == "ok" and d["total"] == 3 and d["passed"] == 3 and d["failed"] == 0 and d["cached"] == 0, d
PY
    count=$((count + 1))
done

# Filter runs only matching test.
out="$("$tmp/l001c" test "$tmp/single.l001" --cc "$cc" --filter "add works" --json)"
python3 - "$out" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
assert d["status"] == "ok" and d["total"] == 1 and d["passed"] == 1 and d["tests"][0]["name"] == "demo::add works", d
PY
count=$((count + 1))

# Normal build succeeds on a file containing test blocks and omits test symbols from emitted C.
"$tmp/l001c" build "$tmp/single.l001" --cc "$cc" -o "$tmp/single-exe"
"$tmp/single-exe"
"$tmp/l001c" emit "$tmp/single.l001" --kind c >"$tmp/single-emitted.c"
if rg -q 'l001_fn_l001_test_' "$tmp/single-emitted.c"; then
    echo "normal emit must omit test functions" >&2
    exit 1
fi
count=$((count + 1))

# Failing test is isolated: subsequent tests still run and pass; overall exit is 1.
cat >"$tmp/failing.l001" <<'L001'
module failing;

test "first passes" {
    std.assert(1 + 1 == 2, &"math");
}

test "second fails" {
    std.assert(1 + 1 == 3, &"boom_assertion");
}

test "third still passes" {
    std.assert(true, &"ok");
}
L001
status=0
out="$("$tmp/l001c" test "$tmp/failing.l001" --cc "$cc" --json)" || status=$?
[[ "$status" -eq 1 ]]
python3 - "$out" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
assert d["status"] == "failed" and d["total"] == 3 and d["passed"] == 2 and d["failed"] == 1, d
by_name = {t["name"]: t for t in d["tests"]}
assert by_name["failing::first passes"]["status"] == "passed"
assert by_name["failing::second fails"]["status"] == "failed"
assert by_name["failing::second fails"]["exit_code"] == 101
assert "boom_assertion" in by_name["failing::second fails"]["stderr"]
assert by_name["failing::third still passes"]["status"] == "passed"
PY
count=$((count + 1))

# 2. Multi-module selective incremental test caching.
proj="$tmp/proj"
mkdir -p "$proj/src"
cat >"$proj/l001.toml" <<'TOML'
[project]
name = "inc_tests"
language = "0.1"
entry = "src/main.l001"
TOML

cat >"$proj/src/alpha.l001" <<'L001'
module alpha;

pub fn twice(x: I64) -> I64 {
    return x * 2;
}

test "smoke" {
    std.assert(twice(21) == 42, &"alpha twice");
}
L001

cat >"$proj/src/beta.l001" <<'L001'
module beta;

pub fn triple(x: I64) -> I64 {
    return x * 3;
}

test "smoke" {
    std.assert(triple(14) == 42, &"beta triple");
}
L001

cat >"$proj/src/main.l001" <<'L001'
module main;

import alpha;
import beta;

test "integration" {
    std.assert(alpha.twice(6) + beta.triple(10) == 42, &"combined");
}
L001

# Run 1 (cold): all 3 tests execute (alpha::smoke and beta::smoke do not collide).
r1="$("$tmp/l001c" test "$proj" --cc "$cc" --incremental --json)"
python3 - "$r1" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
assert d["status"] == "ok" and d["total"] == 3 and d["passed"] == 3 and d["cached"] == 0, d
PY
count=$((count + 1))

# Run 2 (no changes): all 3 tests hit cache.
r2="$("$tmp/l001c" test "$proj" --cc "$cc" --incremental --json)"
python3 - "$r2" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
assert d["status"] == "ok" and d["total"] == 3 and d["passed"] == 0 and d["cached"] == 3, d
PY
count=$((count + 1))

# Run 3 (edit beta only): alpha::smoke stays CACHED; beta::smoke and main::integration re-run!
cat >"$proj/src/beta.l001" <<'L001'
module beta;

pub fn triple(x: I64) -> I64 {
    return x + x + x;
}

test "smoke" {
    std.assert(triple(14) == 42, &"beta triple updated");
}
L001
r3="$("$tmp/l001c" test "$proj" --cc "$cc" --incremental --json)"
python3 - "$r3" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
assert d["status"] == "ok" and d["total"] == 3 and d["passed"] == 2 and d["cached"] == 1, d
by_name = {t["name"]: t for t in d["tests"]}
assert by_name["alpha::smoke"]["status"] == "cached"
assert by_name["beta::smoke"]["status"] == "passed"
assert by_name["main::integration"]["status"] == "passed"
PY
count=$((count + 1))

# Run 4 (break beta): failure is reported and NEVER cached on Run 5; alpha::smoke stays cached.
cat >"$proj/src/beta.l001" <<'L001'
module beta;

pub fn triple(x: I64) -> I64 {
    return x * 2;
}

test "smoke" {
    std.assert(triple(14) == 42, &"beta broken");
}
L001
status=0
r4="$("$tmp/l001c" test "$proj" --cc "$cc" --incremental --json)" || status=$?
[[ "$status" -eq 1 ]]
status=0
r5="$("$tmp/l001c" test "$proj" --cc "$cc" --incremental --json)" || status=$?
[[ "$status" -eq 1 ]]
python3 - "$r4" "$r5" <<'PY'
import json, sys
for raw in sys.argv[1:]:
    d = json.loads(raw)
    assert d["status"] == "failed" and d["failed"] == 2 and d["cached"] == 1, d
    by_name = {t["name"]: t for t in d["tests"]}
    assert by_name["alpha::smoke"]["status"] == "cached"
    assert by_name["beta::smoke"]["status"] == "failed"
    assert by_name["main::integration"]["status"] == "failed"
PY
count=$((count + 1))

# 3. Negative checks: pure test calling io, duplicate test name, pub test, empty name.
expect_err() {
    local expected_status="$1" needle="$2"
    shift 2
    local status=0
    "$@" >"$tmp/neg.out" 2>"$tmp/neg.err" || status=$?
    [[ "$status" -eq "$expected_status" ]]
    rg -Fq -- "$needle" "$tmp/neg.err"
    count=$((count + 1))
}

printf 'module bad_io;\ntest "no io" {\n    std.console.print_text(&"x");\n}\n' >"$tmp/bad_io.l001"
expect_err 1 "L001-EFFECT-002" "$tmp/l001c" test "$tmp/bad_io.l001" --cc "$cc"

printf 'module dup;\ntest "same" { std.assert(true, &"a"); }\ntest "same" { std.assert(true, &"b"); }\n' >"$tmp/dup.l001"
expect_err 1 "L001-CHECK-001" "$tmp/l001c" test "$tmp/dup.l001" --cc "$cc"

printf 'module bad_pub;\npub test "x" { std.assert(true, &"a"); }\n' >"$tmp/bad_pub.l001"
expect_err 1 "L001-SYN-005" "$tmp/l001c" test "$tmp/bad_pub.l001" --cc "$cc"

printf 'module empty_name;\ntest "" { std.assert(true, &"a"); }\n' >"$tmp/empty_name.l001"
expect_err 1 "L001-SYN-005" "$tmp/l001c" test "$tmp/empty_name.l001" --cc "$cc"

# 4. Formatter round-trip on test declarations.
"$tmp/l001c" fmt "$tmp/single.l001"
"$tmp/l001c" fmt "$tmp/single.l001" --check
count=$((count + 1))

echo 'native test blocks, std.assert, isolated execution, selective incremental caching, effects, and formatting passed'
echo "L001_CASES=$count"
