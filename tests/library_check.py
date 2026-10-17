#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Counted regressions for the additive --library analysis mode; offline, no providers.

Every check goes through check(), which counts it once and records failures
without relying on assert statements (so python -O cannot remove them).
Contract under test: check/inspect/emit hir|mir/edit accept --library, which
drops only the "entry module must define main" rule; build/run/emit c reject it.
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import traceback

CASES = 0
FAILURES = []

ROOT = next((r for r in Path(__file__).resolve().parents
             if (r / 'tests' / 'validate_diagnostics.py').is_file() and (r / 'schemas').is_dir()),
            Path(__file__).resolve().parent.parent)  # staged copies fall back to the enclosing repo
VALIDATOR = ROOT / 'tests' / 'validate_diagnostics.py'
SCHEMA_DIR = ROOT / 'schemas'

MISSING_MAIN = 'missing fn main() -> I32'
BAD_MAIN = 'main must have signature fn main() -> I32'


def check(condition, message):
    global CASES
    CASES += 1
    if not condition:
        FAILURES.append(message)
    return bool(condition)


def write(root, relative, text):
    path = Path(root) / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode())


def manifest(name, deps=None):
    lines = ['[project]', f'name = "{name}"', 'language = "0.1"', 'entry = "src/main.l001"', '']
    if deps:
        lines.append('[dependencies]')
        lines += [f'{key} = {{ path = "{value}" }}' for key, value in deps.items()]
        lines.append('')
    return '\n'.join(lines)


LIB_FN = 'module lib;\npub fn twice(value: I32) -> I32 { return value + value; }\n'
MAIN_FN = 'fn main() -> I32 { return 0; }\n'

EMPTY_LIBS = {
    'module only': 'module lib;\n',
    'type only': 'module lib;\npub record Pair { a: I32, b: I32 }\npub enum Mode { On, Off }\n',
    'const only': 'module lib;\npub const LIMIT: I32 = 7;\nconst HIDDEN: I64 = 9;\n',
    'public function': LIB_FN,
}

# (label, entry source, wanted code prefix); none declares main so --library
# alone must not hide them.
BAD_BODIES = (
    ('type mismatch', 'module lib;\npub fn f() -> I32 { return "text"; }\n', 'L001-TYPE-'),
    ('unused function body', 'module lib;\nfn dead() -> I32 { let x: Bool = 1; return 0; }\n', 'L001-TYPE-'),
    ('undeclared effect', 'module lib;\nimport std.console;\npub fn f() -> I32 { std.console.print_i64(1); return 0; }\n', 'L001-EFFECT-'),
    ('use after move', 'module lib;\npub fn f() -> I32 {\n    let t: Text = "a";\n    let u: Text = move t;\n    let v: Text = t;\n    return 0;\n}\n', 'L001-'),
    ('syntax error', 'module lib;\npub fn f( {\n', 'L001-SYN-'),
)


def mangle(module, name):
    """Linked symbol name: l001m_<hex module>_<hex name> (as shown by emit hir|mir)."""
    return 'l001m_' + module.encode().hex() + '_' + name.encode().hex()


def project(root, entry_source, extra=None, deps=None, name='proj'):
    root = Path(root)
    write(root, 'l001.toml', manifest(name, deps))
    write(root, 'src/main.l001', entry_source)
    for relative, text in (extra or {}).items():
        write(root, relative, text)
    return root


class Harness:
    def __init__(self, compiler, tmp):
        self.compiler = str(compiler)
        self.tmp = Path(tmp)
        self.fresh = 0
        self.schema_diagnostics = True

    def make(self, entry_source, extra=None, deps=None):
        self.fresh += 1
        return project(self.tmp / f'p{self.fresh}', entry_source, extra, deps)

    def run(self, *args):
        return subprocess.run([self.compiler, *map(str, args)], capture_output=True,
                              text=True, timeout=180, cwd=self.tmp)

    def diag(self, path, *extra):
        result = self.run('check', path, *extra, '--diagnostics', 'json')
        try:
            data = json.loads(result.stdout)
        except ValueError:
            data = None
        if self.schema_diagnostics:
            self.validate('diagnostics', 'check --diagnostics json', result.stdout)
        return result, data

    def validate(self, schema, label, text):
        """Count one check: text parses as JSON and satisfies schemas/<schema>-v1.json."""
        self.fresh += 1
        (self.tmp / 'schemas').mkdir(exist_ok=True)
        path = self.tmp / 'schemas' / f'schema-{self.fresh}.json'
        path.write_text(text)
        done = subprocess.run([sys.executable, str(VALIDATOR), str(SCHEMA_DIR / f'{schema}-v1.json'), str(path)],
                              capture_output=True, text=True, timeout=60)
        return check(done.returncode == 0,
                     f'{label}: output violates {schema}-v1 schema: {done.stderr[-300:]!r} {text[:200]!r}')

    def json_of(self, result):
        try:
            return json.loads(result.stdout)
        except ValueError:
            return None


def expect_ok(h, label, path, *extra):
    result, data = h.diag(path, *extra)
    return check(result.returncode == 0 and data is not None and data.get('status') == 0
                 and data.get('diagnostics') == [],
                 f'{label}: expected clean check, got exit {result.returncode} {result.stdout[:300]!r} {result.stderr[:200]!r}')


def expect_source_error(h, label, path, prefix, message=None, *extra):
    result, data = h.diag(path, *extra)
    ok = check(result.returncode == 1 and data is not None and data.get('status') == 1 and data.get('diagnostics'),
               f'{label}: expected source error exit 1, got {result.returncode} {result.stdout[:300]!r}')
    if not ok:
        return None
    first = data['diagnostics'][0]
    check(first.get('severity') == 'error' and first.get('category') == 'source'
          and first.get('code', '').startswith(prefix),
          f'{label}: unexpected diagnostic {first.get("code")!r}/{first.get("category")!r}, wanted {prefix}*')
    if message is not None:
        check(message in first.get('message', ''), f'{label}: message {first.get("message")!r} lacks {message!r}')
    return first


def empty_libraries(h):
    for label, source in EMPTY_LIBS.items():
        path = h.make(source)
        expect_ok(h, f'{label} library check', path, '--library')
        expect_source_error(h, f'{label} default check needs main', path, 'L001-CHECK-', MISSING_MAIN)
        result = h.run('check', path, '--library')
        check(result.returncode == 0,
              f'{label}: plain-text library check failed: {result.stderr[:200]!r}')
    # manifest-only: an entry file that holds nothing but the module header, with no
    # other source files anywhere in the package.
    path = h.make('module lib;\n')
    check(sorted(p.name for p in (path / 'src').iterdir()) == ['main.l001'],
          'manifest-only fixture unexpectedly has extra sources')
    expect_ok(h, 'manifest-only library', path, '--library')
    # Multi-module library: imports resolve and are fully checked.
    path = h.make('module lib;\nimport lib.math;\npub fn four() -> I32 { return lib.math.two() + lib.math.two(); }\n',
                  {'src/lib/math.l001': 'module lib.math;\npub fn two() -> I32 { return 2; }\n'})
    expect_ok(h, 'multi-module library', path, '--library')
    path = h.make('module lib;\nimport lib.math;\npub fn four() -> I32 { return lib.math.two() + lib.math.missing(); }\n',
                  {'src/lib/math.l001': 'module lib.math;\npub fn two() -> I32 { return 2; }\n'})
    expect_source_error(h, 'multi-module library bad call', path, 'L001-', None, '--library')


def default_main_rules(h):
    # A library with a valid main is fine under both modes, with identical output.
    path = h.make(LIB_FN + MAIN_FN)
    expect_ok(h, 'library with valid main (--library)', path, '--library')
    expect_ok(h, 'library with valid main (default)', path)
    # An invalid main is never excused by --library.
    for label, signature in (('wrong result type', 'fn main() -> I64 { return 0; }'),
                             ('parameter', 'fn main(argc: I32) -> I32 { return argc; }')):
        path = h.make('module lib;\n' + signature + '\n')
        default = expect_source_error(h, f'{label} default', path, 'L001-CHECK-', BAD_MAIN)
        library = expect_source_error(h, f'{label} --library', path, 'L001-CHECK-', BAD_MAIN, '--library')
        check(default is not None and library is not None and default['code'] == library['code'],
              f'{label}: --library changed the invalid-main code')
    # An extern main is not an entry point and is rejected in both modes.
    path = h.make('module lib;\nextern "C" fn main() -> I32 !{ffi};\n')
    default = expect_source_error(h, 'extern main default', path, 'L001-CHECK-', BAD_MAIN)
    library = expect_source_error(h, 'extern main --library', path, 'L001-CHECK-', BAD_MAIN, '--library')
    check(default is not None and library is not None and default['code'] == library['code'],
          'extern main: --library changed the diagnostic code')
    # Constant evaluation is identical in both modes.
    path = h.make('module lib;\npub const BIG: I32 = 2147483647 + 1;\n')
    first = expect_source_error(h, 'const overflow --library', path, 'L001-CHECK-',
                                'constant expression out of range for I32', '--library')
    check(first is not None and first.get('span') is not None and first['span']['line'] == 2,
          'const overflow diagnostic lacks the constant expression span')
    expect_source_error(h, 'const overflow with main default', h.make(
        'module lib;\npub const BIG: I32 = 2147483647 + 1;\n' + MAIN_FN), 'L001-CHECK-',
        'constant expression out of range for I32')
    # An invalid main body is still validated.
    path = h.make('module lib;\nfn main() -> I32 { return "x"; }\n')
    expect_source_error(h, 'main body type error under --library', path, 'L001-TYPE-', None, '--library')
    # --library does not hide errors that exist next to a valid main: output identical.
    path = h.make('module lib;\nfn bad() -> I32 { return true; }\n' + MAIN_FN)
    default, _ = h.diag(path)
    library, _ = h.diag(path, '--library')
    check(default.returncode == 1 and library.returncode == 1 and default.stdout == library.stdout,
          'body diagnostics differ between default and --library when main is present')


def invalid_bodies(h):
    for label, source, prefix in BAD_BODIES:
        path = h.make(source)
        first = expect_source_error(h, f'{label} (--library)', path, prefix, None, '--library')
        if first is not None:
            check(first.get('code') != 'L001-CHECK-001' or MISSING_MAIN not in first.get('message', ''),
                  f'{label}: --library reported the missing-main error instead of the real defect')
            check(first.get('file') is not None and str(first['file']).endswith('/src/main.l001')
                  and first.get('span') is not None,
                  f'{label}: diagnostic lacks a file/span in the library entry')
        # With main added, library and default give the same verdict and diagnostics.
        with_main = h.make(source + MAIN_FN)
        a, _ = h.diag(with_main)
        b, _ = h.diag(with_main, '--library')
        check(a.returncode == 1 and a.stdout == b.stdout and a.returncode == b.returncode,
              f'{label}: --library and default diagnostics differ when main is present')


def inspection(h):
    path = h.make(LIB_FN)
    for kind, name in (('symbol', 'lib.twice'), ('callers', 'lib.twice'), ('layout', 'lib.Pair'),
                       ('cost', 'lib.twice')):
        source = LIB_FN + ('pub record Pair { a: I32, b: I32 }\n' if kind == 'layout' else '')
        target = h.make(source)
        result = h.run('inspect', kind, name, target, '--library', '--json')
        data = h.json_of(result)
        h.validate('inspection', f'inspect {kind} --library', result.stdout)
        check(result.returncode == 0 and data is not None and data.get('status') == 'ok'
              and data.get('kind') == kind,
              f'inspect {kind} --library failed: exit {result.returncode} {result.stdout[:300]!r} {result.stderr[:200]!r}')
        without = h.run('inspect', kind, name, target, '--json')
        check(without.returncode != 0 and 'ok' not in (h.json_of(without) or {}).get('status', ''),
              f'inspect {kind} succeeded without --library on a main-less project')
    result = h.run('inspect', 'symbol', 'lib.twice', path, '--library', '--json')
    data = h.json_of(result)
    summary = (data or {}).get('result', {}).get('summary', {})
    check(summary.get('qualified_name') == 'lib.twice' and summary.get('parameters')
          and summary['parameters'][0].get('ownership') == 'copy',
          f'inspect symbol --library metadata incomplete: {summary}')
    meta = h.run('check', path, '--library', '--dump-metadata')
    listing = h.json_of(meta)
    names = [x.get('qualified_name') for x in (listing or {}).get('functions', [])]
    h.validate('symbol-metadata', '--dump-metadata --library', meta.stdout)
    h.validate('inspection', 'inspect symbol --library', h.run('inspect', 'symbol', 'lib.twice', path, '--library', '--json').stdout)
    check(meta.returncode == 0 and 'lib.twice' in names and 'main' not in names,
          f'--dump-metadata --library wrong: exit {meta.returncode} {names}')
    check(summary.get('symbol_id') == next((x['symbol_id'] for x in (listing or {}).get('functions', [])
                                            if x.get('qualified_name') == 'lib.twice'), None),
          'inspect symbol and --dump-metadata disagree on symbol_id')
    # Unknown symbols stay a query error, not a crash.
    result = h.run('inspect', 'symbol', 'lib.nope', path, '--library', '--json')
    data = h.json_of(result)
    h.validate('inspection', 'unknown symbol error', result.stdout)
    check(result.returncode != 0 and data is not None and data.get('status') == 'error'
          and data['error']['code'] == 'L001-QUERY-001', f'unknown symbol under --library: {result.stdout[:200]!r}')
    # Invalid library bodies stop inspection with a source diagnostic.
    bad = h.make('module lib;\npub fn f() -> I32 { return "x"; }\n')
    result = h.run('inspect', 'symbol', 'lib.f', bad, '--library', '--json')
    check(result.returncode != 0, 'inspect --library accepted an invalid library')
    check(result.stdout.strip() == '' or h.validate('inspection', 'inspect invalid library', result.stdout),
          'inspect invalid library wrote unvalidated stdout')


def emission(h):
    empty = h.make('module lib;\n')
    full = h.make(LIB_FN)
    for kind, header, marker in (('hir', 'l001-hir-v1', 'module '), ('mir', 'l001-mir-v1', 'function ')):
        for label, path, want in (('empty', empty, False), ('function', full, True)):
            result = h.run('emit', path, '--kind', kind, '--library')
            check(result.returncode == 0 and result.stdout.startswith(header),
                  f'emit {kind} --library ({label}) failed: exit {result.returncode} {result.stderr[:200]!r}')
            symbol = mangle('lib', 'twice')
            marker = f'function {symbol} ' if kind == 'mir' else f' {symbol} '
            check((marker in result.stdout) == want,
                  f'emit {kind} --library ({label}) linked function {symbol} presence wrong')
            again = h.run('emit', path, '--kind', kind, '--library')
            check(again.stdout == result.stdout, f'emit {kind} --library ({label}) is not deterministic')
        without = h.run('emit', full, '--kind', kind)
        check(without.returncode == 1, f'emit {kind} without --library should fail on main-less project')
    # MIR validation runs: an invalid library does not emit.
    bad = h.make('module lib;\npub fn f() -> I32 { return "x"; }\n')
    for kind in ('hir', 'mir'):
        result = h.run('emit', bad, '--kind', kind, '--library')
        check(result.returncode == 1 and not result.stdout.startswith('l001-'),
              f'emit {kind} --library emitted for an invalid library')


def artifact_names(path):
    return sorted(p.name for p in Path(path).parent.iterdir() if p.name.startswith(Path(path).name))


def rejected_artifacts(h):
    path = h.make(LIB_FN + MAIN_FN)
    cases = (('build', ['build', path, '-o', h.tmp / 'lib-out']),
             ('build release', ['build', path, '-o', h.tmp / 'lib-out', '--release']),
             ('run', ['run', path]),
             ('emit c', ['emit', path, '--kind', 'c', '-o', h.tmp / 'lib-out.c']),
             ('emit c stdout', ['emit', path, '--kind', 'c']))
    for label, argv in cases:
        before = sorted(p.name for p in h.tmp.iterdir())
        result = h.run(*argv, '--library', '--diagnostics', 'json')
        data = h.json_of(result)
        h.validate('diagnostics', f'{label} --library rejection', result.stdout)
        first = (data or {}).get('diagnostics', [{}])[0] if data and data.get('diagnostics') else {}
        check(result.returncode == 2 and data is not None and data.get('status') == 2,
              f'{label} --library: wanted exit 2, got {result.returncode} {result.stdout[:200]!r}')
        check(first.get('code') == 'L001-CLI-001' and first.get('category') == 'configuration',
              f'{label} --library: wanted L001-CLI-001/configuration, got {first}')
        check('--library' in first.get('message', '') or 'library' in first.get('message', ''),
              f'{label} --library: message does not name the option: {first.get("message")!r}')
        check(sorted(p.name for p in h.tmp.iterdir()) == before and not (h.tmp / 'lib-out').exists(),
              f'{label} --library left artifacts behind')
    # Rejected even for an otherwise-invalid library: the option error wins before analysis.
    bad = h.make('module lib;\npub fn f() -> I32 { return "x"; }\n')
    result = h.run('build', bad, '-o', h.tmp / 'lib-out2', '--library', '--diagnostics', 'json')
    data = h.json_of(result)
    check(result.returncode == 2 and data and data['diagnostics'][0]['code'] == 'L001-CLI-001'
          and not (h.tmp / 'lib-out2').exists(), 'build --library on invalid project did not fail as CLI-001 first')
    # Options that never take --library stay rejected.
    result = h.run('fmt', '--check', path, '--library')
    check(result.returncode == 2, f'fmt accepted --library: exit {result.returncode}')
    result = h.run('check', path, '--library', '--bogus', '--diagnostics', 'json')
    check(result.returncode == 2, 'unknown option next to --library was not rejected')
    # Default build/run are unchanged.
    app = h.make('module app;\n' + MAIN_FN)
    binary = h.tmp / 'app-out'
    cc = os.environ.get('L001_TEST_CC', 'gcc')
    built = h.run('build', app, '--cc', cc, '-o', binary)
    check(built.returncode == 0 and binary.is_file(), f'default build regressed: {built.stderr[-300:]!r}')


def edits(h):
    source = LIB_FN + 'pub fn id(value: I32) -> I32 { return value; }\n'
    path = h.make(source)
    target = path / 'src/main.l001'
    original = target.read_text()
    meta = h.json_of(h.run('check', path, '--library', '--dump-metadata'))
    item = next((x for x in (meta or {}).get('functions', []) if x.get('qualified_name') == 'lib.twice'), None)
    if not check(item is not None, f'no metadata for lib.twice under --library: {meta}'):
        return
    base = {'schema_version': 1, 'document': 'src/main.l001', 'expected_hash': item['document_hash'],
            'symbol': 'lib.twice'}
    good = 'pub fn twice(value: I32) -> I32 { return value + value + 0; }'
    requests = {
        'preview': dict(base, replacement=good),
        'apply': dict(base, replacement=good, apply=True),
        'stale': dict(base, expected_hash='0' * 16, replacement=good, apply=True),
        'type': dict(base, replacement='pub fn twice(value: I32) -> I32 { return "x"; }', apply=True),
        'syntax': dict(base, replacement='pub fn twice(value: I32) -> I32 { return ; }', apply=True),
        'unknown': dict(base, symbol='lib.nope', replacement=good, apply=True),
        'main': dict(base, replacement='pub fn main() -> I32 { return 1; }\npub fn twice(value: I32) -> I32 { return value; }',
                     apply=True),
    }
    for name, request in requests.items():
        (h.tmp / f'e-{name}.json').write_text(json.dumps(request))
        done = subprocess.run([sys.executable, str(VALIDATOR), str(SCHEMA_DIR / 'edit-request-v1.json'),
                               str(h.tmp / f'e-{name}.json')], capture_output=True, text=True, timeout=60)
        check(done.returncode == 0, f'edit request {name} violates edit-request-v1: {done.stderr[-200:]!r}')

    def run(name, *flags):
        result = h.run('edit', h.tmp / f'e-{name}.json', path, *flags, '--json')
        h.validate('edit-response', f'edit {name} {flags}', result.stdout)
        return result.returncode, h.json_of(result)

    # Without --library the main-less project cannot be edited and stays untouched.
    status, report = run('preview')
    check(status != 0 and report and report['status'] == 'error' and report['applied'] is False
          and target.read_text() == original, f'default edit on main-less project: {status} {report}')
    status, report = run('preview', '--library')
    check(status == 0 and report and report['status'] == 'preview' and report['applied'] is False
          and 'lib' in report['rechecked_modules'] and target.read_text() == original,
          f'edit preview --library wrong or touched the file: {status} {report}')
    check(report and report.get('diff') and 'value + value + 0' in json.dumps(report['diff']),
          'edit preview --library produced no diff')
    for name, wanted in (('stale', None), ('type', None), ('syntax', None), ('unknown', None)):
        status, report = run(name, '--library')
        check(status != 0 and report and report['status'] == 'error' and report['applied'] is False
              and report['error']['code'].startswith('L001-EDIT-') and target.read_text() == original,
              f'edit {name} --library was not rejected cleanly: {status} {report}')
    # A candidate overlay that turns the library invalid in another way is rejected too.
    status, report = run('main', '--library')
    check(target.read_text() == original and (status != 0 or report['applied'] is False),
          f'edit adding a non-conforming main modified the library: {status} {report}')
    status, report = run('apply', '--library')
    after = target.read_text()
    check(status == 0 and report and report['status'] == 'applied' and report['applied'] is True
          and 'value + value + 0' in after and after != original,
          f'edit apply --library failed: {status} {report}')
    check(after.replace('value + value + 0', 'value + value') == original,
          'edit apply --library changed more than the requested declaration')
    expect_ok(h, 'library after applied edit', path, '--library')
    # Applying again with the old hash is stale.
    status, report = run('apply', '--library')
    check(status != 0 and report and report['status'] == 'error' and report['applied'] is False,
          f'repeated apply with stale hash succeeded: {status} {report}')
    # Default-mode edits on projects with main are unchanged.
    app = h.make(LIB_FN + MAIN_FN)
    meta = h.json_of(h.run('check', app, '--dump-metadata'))
    item = next(x for x in meta['functions'] if x['qualified_name'] == 'lib.twice')
    (h.tmp / 'e-default.json').write_text(json.dumps({
        'schema_version': 1, 'document': 'src/main.l001', 'expected_hash': item['document_hash'],
        'symbol': 'lib.twice', 'replacement': good}))
    result = h.run('edit', h.tmp / 'e-default.json', app, '--json')
    report = h.json_of(result)
    check(result.returncode == 0 and report and report['status'] == 'preview',
          f'default edit regressed: {result.stdout[:200]!r}')


def incremental(h):
    def report(path, *extra):
        result = h.run('check', path, '--incremental', '--dump-invalidation', *extra)
        h.validate('invalidation', f'invalidation report {extra}', result.stdout)
        return result.returncode, h.json_of(result), result

    # Direction 1: a cached library pass must not satisfy a default check.
    libonly = h.make(LIB_FN)
    status, first, _ = report(libonly, '--library')
    check(status == 0 and first and first['cache_hit'] is False, f'cold library report wrong: {first}')
    status, again, _ = report(libonly, '--library')
    check(status == 0 and again and again['cache_hit'] is True and again['cache_key'] == first['cache_key'],
          f'unchanged library did not hit its cache: {again}')
    result, data = h.diag(libonly, '--incremental')
    clean, clean_data = h.diag(libonly)
    check(result.returncode == 1 and data and data['diagnostics'][0]['message'] == MISSING_MAIN
          and result.stdout == clean.stdout,
          f'default incremental check was contaminated by the library cache: {result.stdout[:300]!r}')
    status, third, _ = report(libonly, '--library')
    check(status == 0, f'library check broke after a failed default check: {third}')

    # Direction 2: a cached default pass must not satisfy a library check.
    app = h.make(LIB_FN + MAIN_FN)
    status, default_first, _ = report(app)
    check(status == 0 and default_first and default_first['cache_hit'] is False,
          f'cold default report wrong: {default_first}')
    status, default_hit, _ = report(app)
    check(status == 0 and default_hit and default_hit['cache_hit'] is True, f'default cache not reused: {default_hit}')
    status, lib_first, _ = report(app, '--library')
    check(status == 0 and lib_first and lib_first['cache_hit'] is False
          and lib_first['cache_key'] != default_first['cache_key'],
          f'library check reused the default cache entry: {lib_first} vs {default_first}')
    status, lib_hit, _ = report(app, '--library')
    check(status == 0 and lib_hit and lib_hit['cache_hit'] is True and lib_hit['cache_key'] == lib_first['cache_key'],
          f'library cache entry not reused: {lib_hit}')
    # Mixed order after an edit: results always equal a clean run.
    (app / 'src/main.l001').write_text('module lib;\npub fn twice(value: I32) -> I32 { return "x"; }\n' + MAIN_FN)
    for flags in ((), ('--library',), (), ('--library',)):
        result, data = h.diag(app, '--incremental', *flags)
        clean, clean_data = h.diag(app, *flags)
        check(result.returncode == 1 and result.stdout == clean.stdout,
              f'incremental {flags or "default"} differs from a clean check after an edit')

    # Incremental build is never available in library mode.
    result = h.run('build', app, '--incremental', '--library', '--diagnostics', 'json')
    check(result.returncode == 2, 'build --incremental --library was not rejected')


def package_sample(h):
    """Root package with local deps whose entry file has no main."""
    def world(root_source):
        h.fresh += 1
        root = Path(h.tmp) / f'world-{h.fresh}'
        write(root, 'l001.toml', manifest('app', {'util': 'deps/util'}))
        write(root, 'src/main.l001', root_source)
        write(root, 'deps/util/l001.toml', manifest('util'))
        write(root, 'deps/util/src/main.l001', 'module util_entry;\npub fn tag() -> I32 { return 5; }\n')
        write(root, 'deps/util/src/util/api.l001', 'module util.api;\npub fn one() -> I32 { return 1; }\n')
        return root

    entry_only = 'module app;\nimport util.api;\nimport util_entry;\npub fn go() -> I32 { return util.api.one() + util_entry.tag(); }\n'
    root = world(entry_only)
    expect_ok(h, 'entry-only package library', root, '--library')
    expect_source_error(h, 'entry-only package default check', root, 'L001-CHECK-', MISSING_MAIN)
    listing = h.run('check', root, '--library', '--dump-interfaces').stdout
    check('module app ' in listing and 'module util.api ' in listing and 'module util_entry ' in listing,
          f'package interfaces missing under --library: {listing[:300]!r}')
    result = h.run('inspect', 'symbol', 'app.go', root, '--library', '--json')
    data = h.json_of(result)
    check(result.returncode == 0 and data and data['status'] == 'ok', 'inspect --library on package library failed')
    result = h.run('emit', root, '--kind', 'mir', '--library')
    check(result.returncode == 0 and f'function {mangle("app", "go")} ' in result.stdout
          and f'function {mangle("util.api", "one")} ' in result.stdout,
          'package library MIR missing dependency or entry functions')
    # Visibility and type rules are not weakened.
    private = world('module app;\nimport util.api;\npub fn go() -> I32 { return util.api.hidden(); }\n')
    write(private, 'deps/util/src/util/api.l001', 'module util.api;\nfn hidden() -> I32 { return 1; }\n')
    expect_source_error(h, 'package library private symbol', private, 'L001-', None, '--library')
    transitive = world('module app;\nimport util.api;\npub fn go() -> I32 { return util.api.one(); }\n')
    write(transitive, 'deps/util/src/util/api.l001', 'module util.api;\npub fn one() -> I32 { return "x"; }\n')
    expect_source_error(h, 'package dependency body error under --library', transitive, 'L001-', None, '--library')
    # A dependency's own main is not special in library mode.
    deps_main = world(entry_only)
    write(deps_main, 'deps/util/src/main.l001', 'module util_entry;\npub fn tag() -> I32 { return 5; }\nfn main() -> I64 { return 0; }\n')
    equivalent = world(entry_only + MAIN_FN)
    write(equivalent, 'deps/util/src/main.l001', 'module util_entry;\npub fn tag() -> I32 { return 5; }\nfn main() -> I64 { return 0; }\n')
    outcome = h.diag(deps_main, '--library')[0].returncode
    default_outcome = h.diag(equivalent)[0].returncode
    check(outcome == default_outcome,
          f'dependency main handling differs: library {outcome} vs default with valid root main {default_outcome}')


def direct_files(h):
    """Plain .l001 source files (no manifest, outside any src/ tree) take the non-bundle path."""
    def source(name, text):
        path = h.tmp / 'direct' / name
        write(path.parent, name, text)
        return path

    for label, text in (('module only', 'module lib;\n'),
                        ('record', 'module lib;\npub record P { a: I32 }\n'),
                        ('const', 'module lib;\nconst X: I32 = 1;\n')):
        path = source('lib.l001', text)
        library = h.run('check', path, '--library')
        default = h.run('check', path)
        check(library.returncode == 0, f'direct file {label}: --library failed: {library.stderr[:200]!r}')
        check(default.returncode == 1 and MISSING_MAIN in default.stderr,
              f'direct file {label}: default check should report the missing main: {default.stderr[:200]!r}')
    # Present main is validated exactly as before in both modes.
    path = source('main.l001', 'module lib;\nfn main() -> I32 { return 0; }\n')
    check(h.run('check', path, '--library').returncode == 0 and h.run('check', path).returncode == 0,
          'direct file with valid main failed')
    path = source('badmain.l001', 'module lib;\nfn main() -> I64 { return 0; }\n')
    for flags in ((), ('--library',)):
        result = h.run('check', path, *flags)
        check(result.returncode == 1 and BAD_MAIN in result.stderr,
              f'direct file bad main {flags}: {result.returncode} {result.stderr[:200]!r}')
    # Failures in the direct source path are reported, not skipped.
    path = source('syntax.l001', 'module lib;\npub fn f( {\n')
    result, data = h.diag(path, '--library')
    check(result.returncode == 1 and data and data['diagnostics'][0]['code'].startswith('L001-SYN-'),
          f'direct file syntax error under --library: {result.stdout[:200]!r}')
    path = source('nomodule.l001', 'pub fn f() -> I32 { return 1; }\n')
    result, data = h.diag(path, '--library')
    check(result.returncode == 1 and data and data['diagnostics'][0]['category'] == 'source',
          f'direct file without module under --library: {result.stdout[:200]!r}')
    # Library-only commands on direct files reject build artifacts as usual.
    path = source('lib.l001', 'module lib;\n')
    result = h.run('build', path, '-o', h.tmp / 'direct' / 'out', '--library')
    check(result.returncode == 2 and not (h.tmp / 'direct' / 'out').exists(),
          'direct file build --library was not rejected cleanly')


MAIN_NAMED = {
    'record': ('pub record main { value: I32 }\n'
               'pub fn make(v: I32) -> main { return main { value: v }; }\n'
               'pub fn qualified(v: I32) -> lib.main { return lib.main { value: v }; }\n',
               'lib.main', 'layout'),
    'enum': ('pub enum main { On, Off }\n'
             'pub fn make() -> main { return main.On; }\n'
             'pub fn qualified() -> lib.main { return lib.main.Off; }\n',
             'lib.main', 'layout'),
    'const': ('pub const main: I32 = 7;\n'
              'pub fn make() -> I32 { return main; }\n'
              'pub fn qualified() -> I32 { return lib.main; }\n',
              None, None),
}


def main_named_declarations(h):
    """An entry-module type or constant named `main` is not the entry function."""
    for label, (body, layout_name, layout_kind) in MAIN_NAMED.items():
        path = h.make('module lib;\n' + body)
        expect_ok(h, f'{label} named main (--library)', path, '--library')
        expect_source_error(h, f'{label} named main default still needs fn main', path,
                            'L001-CHECK-', MISSING_MAIN)
        meta = h.run('check', path, '--library', '--dump-metadata')
        h.validate('symbol-metadata', f'{label} named main metadata', meta.stdout)
        functions = {x.get('qualified_name'): x for x in (h.json_of(meta) or {}).get('functions', [])}
        check(meta.returncode == 0 and {'lib.make', 'lib.qualified'} <= set(functions)
              and 'main' not in functions and 'lib.main' not in functions,
              f'{label} named main: function metadata wrong: {sorted(functions)}')
        types = {x.get('qualified_name'): x for x in (h.json_of(meta) or {}).get('types', [])}
        if layout_kind:
            check(types.get('lib.main', {}).get('kind') == label and types['lib.main'].get('public') is True,
                  f'{label} named main: metadata types lacks public {label} lib.main: {sorted(types)}')
            result = h.run('inspect', 'symbol', 'lib.main', path, '--library', '--json')
            h.validate('inspection', f'{label} named main inspect symbol lib.main', result.stdout)
            data = h.json_of(result)
            summary = ((data or {}).get('result') or {}).get('summary', {})
            check(result.returncode == 0 and data and data['status'] == 'ok'
                  and summary.get('qualified_name') == 'lib.main' and summary.get('kind') == label,
                  f'{label} named main: inspect symbol lib.main wrong: {result.stdout[:300]!r}')
        else:
            check('lib.main' not in types, f'{label} named main: constants must stay absent from type metadata')
        result = h.run('inspect', 'symbol', 'lib.make', path, '--library', '--json')
        h.validate('inspection', f'{label} named main inspect symbol', result.stdout)
        data = h.json_of(result)
        check(result.returncode == 0 and data and data['status'] == 'ok',
              f'{label} named main: inspect symbol lib.make failed: {result.stdout[:200]!r} {result.stderr[:200]!r}')
        if layout_kind:
            result = h.run('inspect', layout_kind, layout_name, path, '--library', '--json')
            h.validate('inspection', f'{label} named main inspect layout', result.stdout)
            data = h.json_of(result)
            check(result.returncode == 0 and data and data['status'] == 'ok',
                  f'{label} named main: inspect layout {layout_name} failed: {result.stdout[:200]!r} {result.stderr[:200]!r}')
        for kind in ('hir', 'mir'):
            emitted = h.run('emit', path, '--kind', kind, '--library')
            check(emitted.returncode == 0 and emitted.stdout.startswith(f'l001-{kind}-v1'),
                  f'{label} named main: emit {kind} --library failed: {emitted.stderr[:200]!r}')
    # Imported consumer: a library module declaring `main` types is usable from an application.
    for label in ('record', 'enum'):
        body = MAIN_NAMED[label][0]
        use = ('    let value: lib.main = lib.make(%s);\n' % ('3' if label == 'record' else '')) \
            + '    return 0;\n'
        project_root = h.make('module app;\nimport lib;\nfn main() -> I32 {\n' + use + '}\n',
                              {'src/lib.l001': 'module lib;\n' + body})
        expect_ok(h, f'{label} named main consumer app (default)', project_root)
        expect_ok(h, f'{label} named main consumer app (--library)', project_root, '--library')
        binary = h.tmp / f'consumer-{label}'
        cc = os.environ.get('L001_TEST_CC', 'gcc')
        built = h.run('build', project_root, '--cc', cc, '-o', binary)
        ran = subprocess.run([str(binary)], capture_output=True, timeout=30).returncode if built.returncode == 0 else None
        check(ran == 0, f'{label} named main consumer app build/run failed: {built.stderr[-300:]!r} exit {ran}')


def direct_public_functions(h):
    """Legacy direct-file path: pub fn is allowed only with explicit --library."""
    directory = h.tmp / 'direct-pub'
    write(directory, 'api.l001', 'module lib;\npub fn twice(v: I32) -> I32 { return v + v; }\n')
    path = directory / 'api.l001'
    original = path.read_text()
    result, data = h.diag(path, '--library')
    check(result.returncode == 0 and data and data['diagnostics'] == [],
          f'direct pub fn under --library failed: {result.stdout[:200]!r} {result.stderr[:200]!r}')
    default, data = h.diag(path)
    check(default.returncode != 0 and data and data['diagnostics'][0]['code'] == 'L001-UNSUPPORTED',
          f'direct pub fn without --library must stay L001-UNSUPPORTED: {default.stdout[:200]!r}')
    # A body error in a direct public function is still reported under --library.
    write(directory, 'bad.l001', 'module lib;\npub fn f() -> I32 { return "x"; }\n')
    result, data = h.diag(directory / 'bad.l001', '--library')
    check(result.returncode == 1 and data and data['diagnostics'][0]['code'] == 'L001-TYPE-001',
          f'direct pub fn body error under --library: {result.stdout[:200]!r}')
    for kind in ('hir', 'mir'):
        emitted = h.run('emit', path, '--kind', kind, '--library')
        # The non-bundle path keeps original function names; module_mangle applies only to bundles.
        marker = re.compile(r'^function pub twice ' if kind == 'mir' else r'^\d+ function @\d+:\d+ pub twice ', re.M)
        found = marker.search(emitted.stdout) is not None
        check(emitted.returncode == 0 and found and mangle('lib', 'twice') not in emitted.stdout,
              f'direct pub fn emit {kind} --library lacks original name `twice`: {emitted.returncode} '
              f'{emitted.stdout[:200]!r} {emitted.stderr[:200]!r}')
        check(h.run('emit', path, '--kind', kind).returncode != 0,
              f'direct pub fn emit {kind} without --library should still be rejected')
    inspected = h.run('inspect', 'symbol', 'lib.twice', path, '--library', '--json')
    h.validate('inspection', 'direct pub fn inspect symbol', inspected.stdout)
    data = h.json_of(inspected)
    check(inspected.returncode == 0 and data and data['status'] == 'ok'
          and data['result']['summary']['qualified_name'] == 'lib.twice',
          f'direct pub fn inspect --library: {inspected.returncode} {inspected.stdout[:200]!r} {inspected.stderr[:200]!r}')
    check(h.run('inspect', 'symbol', 'lib.twice', path, '--json').returncode != 0,
          'direct pub fn inspect without --library should be rejected')
    # Direct-file edit: absolute document path, no PROJECT argument (a source file is not a project).
    sibling = directory / 'sibling.l001'
    write(directory, 'sibling.l001', 'module other;\npub fn keep() -> I32 { return 1; }\n')
    sibling_bytes = sibling.read_bytes()
    meta = h.json_of(h.run('check', path, '--library', '--dump-metadata'))
    item = next((x for x in (meta or {}).get('functions', []) if x.get('qualified_name', '').endswith('twice')), None)
    if not check(item is not None, f'direct pub fn metadata missing under --library: {meta}'):
        return
    good = 'pub fn twice(v: I32) -> I32 { return v + v + 0; }'
    request = {'schema_version': 1, 'document': str(path), 'expected_hash': item['document_hash'],
               'symbol': item['qualified_name'], 'replacement': good}
    for name, body in (('preview', request), ('bad', dict(request, apply=True,
                       replacement='pub fn twice(v: I32) -> I32 { return "x"; }')),
                       ('apply', dict(request, apply=True))):
        (h.tmp / f'e-direct-{name}.json').write_text(json.dumps(body))

    def run_edit(name):
        done = h.run('edit', h.tmp / f'e-direct-{name}.json', '--library', '--json')
        h.validate('edit-response', f'direct pub fn edit {name}', done.stdout)
        return done.returncode, h.json_of(done)

    status, report = run_edit('preview')
    check(status == 0 and report and report['status'] == 'preview' and report['applied'] is False
          and path.read_text() == original and sibling.read_bytes() == sibling_bytes
          and 'v + v + 0' in json.dumps(report.get('diff')),
          f'direct pub fn edit preview must succeed without touching files: {status} {report}')
    status, report = run_edit('bad')
    check(status != 0 and report and report['status'] == 'error' and report['applied'] is False
          and report['error']['code'].startswith('L001-EDIT-') and path.read_text() == original
          and sibling.read_bytes() == sibling_bytes,
          f'type-invalid direct pub fn edit was accepted or applied: {status} {report}')
    status, report = run_edit('apply')
    after = path.read_text()
    check(status == 0 and report and report['status'] == 'applied' and report['applied'] is True
          and after.replace('v + v + 0', 'v + v') == original and after != original
          and sibling.read_bytes() == sibling_bytes,
          f'direct pub fn edit apply must succeed and change only the target: {status} {report}')
    result, data = h.diag(path, '--library')
    check(result.returncode == 0 and data and data['diagnostics'] == [], 'direct file invalid after applied edit')
    status, report = run_edit('apply')
    check(status != 0 and report and report['applied'] is False,
          f'repeated direct apply with stale hash was accepted: {status} {report}')


def main():
    if not __debug__:
        raise SystemExit('library checks require checks to run; Python -O is not permitted')
    parser = argparse.ArgumentParser()
    parser.add_argument('--compiler', type=Path, required=True)
    args = parser.parse_args()
    if not (args.compiler.is_file() and os.access(args.compiler, os.X_OK)):
        raise SystemExit(f'supplied compiler is not an executable file: {args.compiler}')
    with tempfile.TemporaryDirectory(prefix='l001-library-') as folder:
        harness = Harness(args.compiler.resolve(), folder)
        for scenario in (empty_libraries, default_main_rules, invalid_bodies, inspection, emission,
                         rejected_artifacts, edits, incremental, package_sample, direct_files,
                         direct_public_functions, main_named_declarations):
            try:
                scenario(harness)
            except Exception:
                check(False, f'{scenario.__name__} raised:\n{traceback.format_exc()}')
    if FAILURES or CASES == 0:
        for message in FAILURES:
            print('FAIL:', message, file=sys.stderr)
        print(f'{len(FAILURES)} of {CASES} library checks failed', file=sys.stderr)
        raise SystemExit(1)
    print('Library analysis mode: empty libraries, validation, inspection, edits and caches passed')
    print(f'L001_CASES={CASES}')


if __name__ == '__main__':
    main()
