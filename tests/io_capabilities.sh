#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/native_cc.sh"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/l001-io-cap.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT
cc="${L001_TEST_CC:-gcc}"
compiler="$tmp/l001c"
bash "$root/tests/build_compiler.sh" "$compiler"

cases=0
pass() { cases=$((cases + 1)); }

# 1. Comprehensive hermetic mock program (both standalone main and native test blocks)
cat >"$tmp/mock_app.l001" <<'EOF'
module main;

fn run_pipeline(input_path: &Text, out_path: &Text) -> Result<Text, IoError> !{ io } {
    let prefix: Text = match move std.env.get(&"APP_PREFIX") {
        Some(v) => move v,
        None => "default",
    };
    let cwd: Text = std.env.current_dir()?;
    let raw: Text = std.fs.read_text(input_path)?;
    std.fs.mkdir_all(&"/out/nested")?;
    let line1: Text = std.text.concat(&prefix, &":");
    let line2: Text = std.text.concat(&line1, &raw);
    let line3: Text = std.text.concat(&line2, &"@");
    let full: Text = std.text.concat(&line3, &cwd);
    std.fs.write_text(out_path, &full)?;
    std.console.print_text(&full);
    std.console.print_usize(std.process.arg_count());
    match move std.process.arg(0) {
        Some(a0) => {
            std.console.eprint_text(&a0);
        },
        None => {
            std.console.eprint_text(&"no-arg0");
        },
    }
    return Ok(move full);
}

fn early_return_with_mock() -> Result<Text, IoError> !{ io } {
    let _io: IoMock = std.io.mock_begin();
    let _missing: Text = std.fs.read_text(&"/does/not/exist.txt")?;
    return Ok(move _missing);
}

fn nested_scopes_check() -> I32 !{ io } {
    var outer: IoMock = std.io.mock_begin();
    std.io.mock_set_env(&mut outer, &"SCOPE", &"outer");
    std.io.mock_set_file(&mut outer, &"/shared.txt", &"from-outer");
    std.console.print_text(&"outer-before");
    {
        var inner: IoMock = std.io.mock_begin();
        std.io.mock_set_env(&mut inner, &"SCOPE", &"inner");
        std.io.mock_set_file(&mut inner, &"/shared.txt", &"from-inner");
        std.console.print_text(&"inner-msg");
        std.console.print_i64(-7);
        let env_inner: Text = match move std.env.get(&"SCOPE") {
            Some(v) => move v,
            None => "missing",
        };
        std.assert(std.text.equals(&env_inner, &"inner"), &"inner env mismatch");
        let file_inner: Text = match move std.fs.read_text(&"/shared.txt") {
            Ok(v) => move v,
            Err(_e) => "err",
        };
        std.assert(std.text.equals(&file_inner, &"from-inner"), &"inner file mismatch");
        let cap_inner: Text = std.io.mock_stdout(&inner);
        std.assert(std.text.equals(&cap_inner, &"inner-msg\n-7\n"), &"inner stdout mismatch");
    }
    std.console.print_text(&"outer-after");
    let env_outer: Text = match move std.env.get(&"SCOPE") {
        Some(v) => move v,
        None => "missing",
    };
    std.assert(std.text.equals(&env_outer, &"outer"), &"outer env not restored");
    let file_outer: Text = match move std.fs.read_text(&"/shared.txt") {
        Ok(v) => move v,
        Err(_e) => "err",
    };
    std.assert(std.text.equals(&file_outer, &"from-outer"), &"outer file not restored");
    let cap_outer: Text = std.io.mock_stdout(&outer);
    std.assert(std.text.equals(&cap_outer, &"outer-before\nouter-after\n"), &"outer stdout mismatch");
    return 0;
}

test "hermetic pipeline fs env argv console" !{ io } {
    var io: IoMock = std.io.mock_begin();
    let default_cwd: Text = match move std.env.current_dir() {
        Ok(c) => move c,
        Err(_e) => "",
    };
    std.assert(std.text.equals(&default_cwd, &"/mock"), &"default mock cwd must be /mock");
    std.io.mock_set_cwd(&mut io, &"/work");
    std.io.mock_set_env(&mut io, &"APP_PREFIX", &"v1");
    std.io.mock_set_file(&mut io, &"/work/in.txt", &"payload");
    let args: Array<Text> = ["prog-arg", "second"];
    std.io.mock_set_args(&mut io, &args);

    // Host env must be hidden while mocked
    let host_path_hidden: Bool = match move std.env.get(&"PATH") {
        Some(_v) => false,
        None => true,
    };
    std.assert(host_path_hidden, &"host PATH must be hidden inside IoMock");

    // Metadata & streaming open fail-closed check
    std.assert(std.fs.exists(&"/work"), &"mock cwd dir must exist");
    std.assert(std.fs.is_dir(&"/work"), &"mock cwd must be dir");
    std.assert(std.fs.is_file(&"/work/in.txt"), &"mock seeded file must be file");
    std.assert(!std.fs.exists(&"/work/nope.txt"), &"absent file must not exist");
    let stream_blocked: Bool = match move std.fs.open_read(&"/work/in.txt") {
        Ok(_f) => false,
        Err(e) => e.code > 0,
    };
    std.assert(stream_blocked, &"streaming File open must fail closed under IoMock");

    let out: Text = match move run_pipeline(&"/work/in.txt", &"/out/nested/result.txt") {
        Ok(v) => move v,
        Err(_e) => "",
    };
    std.assert(std.text.equals(&out, &"v1:payload@/work"), &"pipeline output mismatch");

    // Verify captured stdout, stderr, mock_get_file, and list_dir
    let cap_out: Text = std.io.mock_stdout(&io);
    std.assert(std.text.equals(&cap_out, &"v1:payload@/work\n2\n"), &"captured stdout mismatch");
    let cap_err: Text = std.io.mock_stderr(&io);
    std.assert(std.text.equals(&cap_err, &"prog-arg\n"), &"captured stderr mismatch");
    let stored: Text = match move std.io.mock_get_file(&io, &"/out/nested/result.txt") {
        Some(v) => move v,
        None => "",
    };
    std.assert(std.text.equals(&stored, &"v1:payload@/work"), &"mock_get_file mismatch");

    // Binary write_bytes / read_bytes roundtrip
    let bin: Array<U8> = [65, 66, 67];
    let wrote_bin: Bool = match move std.fs.write_bytes(&"/out/nested/a.bin", &bin) {
        Ok(_u) => true,
        Err(_e) => false,
    };
    std.assert(wrote_bin, &"write_bytes in mock failed");
    let entries: Array<Text> = match move std.fs.list_dir(&"/out/nested") {
        Ok(xs) => move xs,
        Err(_e) => [],
    };
    std.assert(std.array.len(&entries) == 2, &"list_dir count mismatch");
    std.assert(std.text.equals(&entries[0], &"a.bin"), &"list_dir sorted[0] mismatch");
    std.assert(std.text.equals(&entries[1], &"result.txt"), &"list_dir sorted[1] mismatch");
}

test "nested mock and early return restoration" !{ io } {
    let _r: I32 = nested_scopes_check();
    let failed: Bool = match move early_return_with_mock() {
        Ok(_t) => false,
        Err(e) => e.code > 0,
    };
    std.assert(failed, &"missing virtual file must return Err");
    // Verify host IO is restored after early_return_with_mock dropped its IoMock
    let host_cwd: Text = match move std.env.current_dir() {
        Ok(c) => move c,
        Err(_e) => "",
    };
    std.assert(!std.text.equals(&host_cwd, &"/mock"), &"host cwd must be restored after ? drop");
}

fn main() -> I32 !{ io } {
    let _n: I32 = nested_scopes_check();
    let failed: Bool = match move early_return_with_mock() {
        Ok(_t) => false,
        Err(e) => e.code > 0,
    };
    std.assert(failed, &"early return mock must fail on missing file");
    // After mocks drop, real host console and host argv must work again
    std.console.print_text(&"host-restored");
    std.console.print_usize(std.process.arg_count());
    return 0;
}
EOF

# Format & idempotence check passes on fixture
"$compiler" fmt "$tmp/mock_app.l001"
"$compiler" fmt "$tmp/mock_app.l001" --check
pass

# 2. Native `l001c test` execution (debug & release)
test_json="$("$compiler" test "$tmp/mock_app.l001" --cc "$cc" --json)"
python3 - "$test_json" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
assert data["status"] == "ok", data
assert data["passed"] == 2 and data["failed"] == 0, data
PY
pass

test_rel_json="$("$compiler" test "$tmp/mock_app.l001" --cc "$cc" --release --json)"
python3 - "$test_rel_json" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
assert data["status"] == "ok" and data["passed"] == 2 and data["failed"] == 0, data
PY
pass

# 3. Standalone executable debug & release verify host IO restoration after mock drop
for mode in debug release; do
    extra=()
    [[ "$mode" == release ]] && extra+=(--release)
    "$compiler" build "$tmp/mock_app.l001" --cc "$cc" "${extra[@]}" -o "$tmp/app-$mode" >/dev/null
    out="$("$tmp/app-$mode" host1 host2 host3)"
    [[ "$out" == $'host-restored\n3' ]]
    pass
done

# 4. Zero-overhead verification: program without IoMock must NOT emit L001_HAS_IO_MOCK
cat >"$tmp/plain.l001" <<'EOF'
module main;
fn main() -> I32 !{ io } {
    std.console.print_text(&"plain");
    return 0;
}
EOF
plain_c="$("$compiler" emit "$tmp/plain.l001" --kind c)"
if grep -Eq "#define L001_HAS_IO_MOCK|l001_io_mock_state" <<<"$plain_c"; then
    echo "plain program unexpectedly emitted IoMock runtime" >&2
    exit 1
fi
pass

# 5. ASan + UBSan leak & memory-safety verification at -O0 and -O2
"$compiler" emit "$tmp/mock_app.l001" --kind c >"$tmp/mock_app.c"
if "$cc" -std=c17 -fsanitize=address,undefined -x c - -o "$tmp/asan_probe" <<<'int main(void){return 0;}' 2>/dev/null; then
    for opt in -O0 -O2; do
        l001_native_cc -std=c17 "$opt" -g -fsanitize=address,undefined -fno-omit-frame-pointer \
            "$tmp/mock_app.c" -o "$tmp/mock_app-asan$opt"
        asan_out="$("$tmp/mock_app-asan$opt" a b)"
        [[ "$asan_out" == $'host-restored\n2' ]]
        pass
    done
fi

# 6. `inspect cost` reports allocation and mutation sites for std.io.*
cost_json="$("$compiler" inspect cost main.nested_scopes_check "$tmp/mock_app.l001" --json)"
python3 - "$cost_json" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
assert data["status"] == "ok", data
lowered = [(s["kind"], s["operation"]) for s in data["result"]["lowered_facts"]["sites"]]
assert ("allocation", "io_mock_begin") in lowered, lowered
assert ("mutation", "io_mock_set_env") in lowered, lowered
assert ("mutation", "io_mock_set_file") in lowered, lowered
PY
pass

# 7. Capabilities JSON lists swappable_io_mock_capabilities
caps_json="$("$compiler" capabilities --json)"
python3 - "$caps_json" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
assert "swappable_io_mock_capabilities" in data["implemented"]
PY
pass

# 8. Negative tests: pure fn effect rejection, FFI rejection, non-cloneable rejection, reserved type
cat >"$tmp/neg_effect.l001" <<'EOF'
module main;
fn pure_bad() -> I32 {
    let _io: IoMock = std.io.mock_begin();
    return 0;
}
fn main() -> I32 { return pure_bad(); }
EOF
if out="$("$compiler" check "$tmp/neg_effect.l001" 2>&1)"; then
    echo "expected L001-EFFECT-002 for pure fn calling std.io.mock_begin" >&2
    exit 1
fi
grep -Fq "L001-EFFECT-002" <<<"$out"
pass

cat >"$tmp/neg_ffi.l001" <<'EOF'
module main;
extern "C" fn bad_ffi(x: IoMock) -> I32 !{ ffi };
fn main() -> I32 { return 0; }
EOF
if out="$("$compiler" check "$tmp/neg_ffi.l001" 2>&1)"; then
    echo "expected L001-FFI-001 for extern C taking IoMock" >&2
    exit 1
fi
grep -Fq "L001-FFI-001" <<<"$out"
pass

cat >"$tmp/neg_clone.l001" <<'EOF'
module main;
fn main() -> I32 !{ io } {
    let m: IoMock = std.io.mock_begin();
    let xs: Array<IoMock> = [move m];
    let _ys: Array<IoMock> = std.array.clone(&xs);
    return 0;
}
EOF
if out="$("$compiler" check "$tmp/neg_clone.l001" 2>&1)"; then
    echo "expected non-cloneable diagnostic for Array<IoMock>" >&2
    exit 1
fi
grep -Fq "not cloneable" <<<"$out"
pass

cat >"$tmp/neg_reserved.l001" <<'EOF'
module main;
record IoMock { x: I32 }
fn main() -> I32 { return 0; }
EOF
if out="$("$compiler" check "$tmp/neg_reserved.l001" 2>&1)"; then
    echo "expected reserved standard type diagnostic for record IoMock" >&2
    exit 1
fi
grep -Fq "IoMock is a reserved standard type" <<<"$out"
pass

echo "swappable IoMock !{io} capabilities, nested scopes, host restoration, zero-overhead emission, sanitizers, cost, and rejections passed"
echo "L001_CASES=$cases"
