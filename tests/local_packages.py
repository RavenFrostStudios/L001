#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Counted offline local-package regressions; no network, providers or registry.

Every check goes through check(), which counts it once and records failures
without relying on assert statements (so python -O cannot remove them).
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import traceback

CASES = 0
FAILURES = []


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


def manifest(name, deps=None, native=None):
    lines = ['[project]', f'name = "{name}"', 'language = "0.1"', 'entry = "src/main.l001"', '']
    if deps:
        lines.append('[dependencies]')
        lines += [f'{key} = {{ path = "{value}" }}' for key, value in deps.items()]
        lines.append('')
    if native:
        lines.append('[native]')
        for key, values in native.items():
            lines.append(key + ' = [' + ', '.join(f'"{value}"' for value in values) + ']')
        lines.append('')
    return '\n'.join(lines)


def entry(module, body='return 77;'):
    return f'module {module};\npub fn tag() -> I32 {{ return 1; }}\nfn main() -> I32 {{ {body} }}\n'


TYPES = '''module shape.types;
import std.console;

pub record Pair { a: I32, b: I32 }
pub enum Mode { On, Off }

fn hidden() -> I32 { return 1; }
pub fn make(a: I32, b: I32) -> Pair { return Pair { a: a, b: b }; }
pub fn label() -> Text { return "ok"; }
pub fn describe(n: I32) -> Result<Text, I32> {
    if n < 0 { return Err(n); }
    return Ok(label());
}
pub fn uses_hidden() -> I32 { return hidden(); }
'''

BASE_ENTRY = '''module base_entry;
pub fn tag() -> I32 { return 5; }
fn main() -> I32 { return 77; }
'''

LEFT_API = '''module left.api;
import shape.types;

pub fn total() -> I32 {
    let pair: shape.types.Pair = shape.types.make(3, 4);
    return pair.a + pair.b;
}
'''

RIGHT_API = '''module right.api;
import shape.types;

pub fn mode() -> shape.types.Mode { return shape.types.Mode.On; }
'''

NAT_FFI = '''module nat.ffi;

extern "C" fn nat_twice(value: I64) -> I64 !{ffi};
extern "C" fn nat_plus_one(value: I64) -> I64 !{ffi};

pub fn doubled(value: I64) -> I64 !{ffi} { return nat_plus_one(nat_twice(value)); }
'''

ROOT_MAIN = '''module app;
import base_entry;
import left.api;
import nat.ffi;
import right.api;
import shape.types;
import std.text;

fn seven() -> I32 { return left.api.total(); }

fn main() -> I32 !{ffi} {
    if seven() != 7 { return 10; }
    let mode: shape.types.Mode = right.api.mode();
    match mode {
        shape.types.Mode.On => { },
        shape.types.Mode.Off => { return 11; },
    }
    let good: Result<Text, I32> = shape.types.describe(3);
    match move good {
        Ok(text) => { if std.text.byte_len(&text) != 2 { return 12; } },
        Err(_) => { return 13; },
    }
    let bad: Result<Text, I32> = shape.types.describe(-4);
    match move bad {
        Ok(_) => { return 14; },
        Err(code) => { if code != -4 { return 15; } },
    }
    let pair: shape.types.Pair = shape.types.make(1, 2);
    if pair.a + pair.b != 3 { return 16; }
    if base_entry.tag() != 5 { return 17; }
    if nat.ffi.doubled(21) != 43 { return 18; }
    return 0;
}
'''

ONE_C = '''#include "l001_modules.h"
#include "nat_cfg.h"
#include <math.h>

int64_t nat_twice(int64_t value) {
    return (int64_t)fmod((double)value * NAT_FACTOR, 1000.0);
}
'''

TWO_C = '''#include "l001_modules.h"

int64_t nat_plus_one(int64_t value) { return value + 1; }
'''


def make_world(root):
    """Root app with direct deps base/left/right/nat; left and right share base."""
    root = Path(root)
    write(root, 'l001.toml', manifest('app', {
        'base': 'deps/base', 'left': 'deps/left', 'right': 'deps/right', 'nat': 'deps/nat pkg'}))
    write(root, 'src/main.l001', ROOT_MAIN)
    write(root, 'deps/base/l001.toml', manifest('base'))
    write(root, 'deps/base/src/main.l001', BASE_ENTRY)
    write(root, 'deps/base/src/shape/types.l001', TYPES)
    write(root, 'deps/left/l001.toml', manifest('left', {'base': '../base'}))
    write(root, 'deps/left/src/main.l001', entry('left_entry'))
    write(root, 'deps/left/src/left/api.l001', LEFT_API)
    write(root, 'deps/right/l001.toml', manifest('right', {'base': '../base'}))
    write(root, 'deps/right/src/main.l001', entry('right_entry'))
    write(root, 'deps/right/src/right/api.l001', RIGHT_API)
    nat = 'deps/nat pkg'
    write(root, nat + '/l001.toml', manifest('nat', native={
        'sources': ['native src/two.c', 'native src/one.c'],
        'include_dirs': ['native include'], 'libraries': ['m']}))
    write(root, nat + '/src/main.l001', entry('nat_entry'))
    write(root, nat + '/src/nat/ffi.l001', NAT_FFI)
    write(root, nat + '/native src/one.c', ONE_C)
    write(root, nat + '/native src/two.c', TWO_C)
    write(root, nat + '/native include/nat_cfg.h', '#define NAT_FACTOR 2\n')
    return root


def edit(path, old, new):
    text = Path(path).read_text()
    if text.count(old) != 1:
        raise RuntimeError(f'fixture edit target not unique in {path}: {old!r}')
    Path(path).write_text(text.replace(old, new))


class Harness:
    def __init__(self, compiler, cc, tmp):
        self.compiler = str(compiler)
        self.cc = cc
        self.tmp = Path(tmp)
        self.fresh = 0

    def world(self):
        self.fresh += 1
        return make_world(self.tmp / f'world-{self.fresh}')

    def clone(self, source):
        self.fresh += 1
        target = self.tmp / f'world-{self.fresh}'
        shutil.copytree(source, target)
        return target

    def run(self, *args, cwd=None):
        return subprocess.run([self.compiler, *map(str, args)], capture_output=True,
                              text=True, timeout=180, cwd=cwd or self.tmp)

    def diag(self, project, *extra):
        result = self.run('check', project, *extra, '--diagnostics', 'json')
        try:
            data = json.loads(result.stdout)
        except ValueError:
            data = None
        return result, data

    def reject(self, label, project, statuses, prefixes, category=None, code=None,
               file_suffix=None, span_has=None, message_has=None, span_nonempty=False):
        """Expect a coded failing diagnostic; every sub-assertion is one counted check."""
        result, data = self.diag(project)
        ok = check(result.returncode in statuses and data is not None
                   and data.get('status') == result.returncode,
                   f'{label}: exit {result.returncode} not in {statuses} or invalid JSON: '
                   f'{result.stdout[:200]!r} {result.stderr[:200]!r}')
        if not ok or not data.get('diagnostics'):
            check(False, f'{label}: no diagnostics reported')
            return None
        first = data['diagnostics'][0]
        check(first.get('severity') == 'error' and any(first.get('code', '').startswith(p) for p in prefixes),
              f'{label}: unexpected code {first.get("code")!r}, wanted prefix in {prefixes}')
        if category is not None:
            check(first.get('category') == category, f'{label}: category {first.get("category")!r}')
        if code is not None:
            check(first.get('code') == code, f'{label}: code {first.get("code")!r} != {code}')
        if message_has is not None:
            check(message_has in first.get('message', ''), f'{label}: message {first.get("message")!r}')
        if file_suffix is not None:
            location = first.get('file')
            check(location is not None and Path(location).resolve().as_posix().endswith(file_suffix),
                  f'{label}: diagnostic file {location!r} does not end with {file_suffix}')
        if span_has is not None:
            span, location = first.get('span'), first.get('file')
            text = b''
            if span and location and Path(location).is_file():
                text = Path(location).read_bytes()[span['start']:span['end']]
            check(span_has.encode() in text, f'{label}: span text {text!r} lacks {span_has!r}')
        if span_nonempty:
            span, location = first.get('span'), first.get('file')
            text = b''
            if span and location and Path(location).is_file():
                text = Path(location).read_bytes()[span['start']:span['end']]
            check(len(text) > 0, f'{label}: diagnostic span is missing or empty')
        return first


def positive(h):
    world = h.world()
    result, data = h.diag(world)
    check(result.returncode == 0 and data is not None and data['status'] == 0 and data['diagnostics'] == [],
          f'positive check failed: {result.stdout[:300]!r} {result.stderr[:300]!r}')

    listing = h.run('check', world, '--dump-interfaces').stdout
    modules = re.findall(r'^module (\S+) interface=[0-9a-f]{16}$', listing, re.M)
    expected = {'app', 'base_entry', 'left.api', 'nat.ffi', 'right.api', 'shape.types'}
    check(expected <= set(modules), f'missing modules in interface dump: {sorted(expected - set(modules))}')
    check(len(modules) == len(set(modules)) and modules.count('shape.types') == 1,
          f'diamond dependency was not deduplicated: {modules}')

    for profile in ('debug', 'release'):
        binary = h.tmp / f'positive-{profile}'
        flags = ['--release'] if profile == 'release' else []
        built = h.run('build', world, '--cc', h.cc, '-o', binary, *flags)
        if not check(built.returncode == 0 and binary.is_file(),
                     f'{profile} build failed: {built.stdout[-300:]!r} {built.stderr[-500:]!r}'):
            continue
        run = subprocess.run([str(binary)], capture_output=True, timeout=30)
        check(run.returncode == 0, f'{profile} program exit {run.returncode} (10-18 locate the failing step)')
        try:
            meta = json.loads(Path(str(binary) + '.build.json').read_text())
            compiler_flags = meta['flags']
        except (OSError, ValueError, KeyError):
            check(False, f'{profile}: build metadata unreadable')
            continue
        two = [i for i, v in enumerate(compiler_flags) if v.endswith('/native src/two.c')]
        one = [i for i, v in enumerate(compiler_flags) if v.endswith('/native src/one.c')]
        check(len(two) == 1 and len(one) == 1 and two[0] < one[0],
              f'{profile}: dependency native sources missing, repeated or reordered: {compiler_flags}')
        includes = [compiler_flags[i + 1] for i, v in enumerate(compiler_flags[:-1]) if v == '-I']
        check(any(p.endswith('/nat pkg/native include') for p in includes),
              f'{profile}: dependency include dir lost its package origin/spaces: {includes}')
        check(compiler_flags.count('-lm') == 1, f'{profile}: -lm count {compiler_flags.count("-lm")}')
        sources = [Path(str(binary) + '.c')] + sorted(Path(str(binary) + '.units').glob('*.[ch]'))
        mains = sum(len(re.findall(r'\bint\s+main\s*\(', p.read_text())) for p in sources if p.is_file())
        check(mains == 1, f'{profile}: expected exactly one native main, found {mains}')
        again = h.run('build', world, '--cc', h.cc, '-o', binary, *flags)
        try:
            repeated = json.loads(Path(str(binary) + '.build.json').read_text())['flags']
        except (OSError, ValueError, KeyError):
            repeated = None
        check(again.returncode == 0 and repeated == compiler_flags, f'{profile}: rebuild flag order is not deterministic')
    return world


def caches(h):
    world = h.world()

    def report(*extra):
        result = h.run('check', world, '--incremental', '--dump-invalidation', *extra)
        try:
            return result.returncode, json.loads(result.stdout)
        except ValueError:
            return result.returncode, None

    types = world / 'deps/base/src/shape/types.l001'
    status, first = report()
    check(status == 0 and first and first['cache_hit'] is False and first['proof_status'] == 'not_reused'
          and {'app', 'shape.types', 'left.api'} <= set(first['rechecked_modules']),
          f'cold dependency cache report wrong: {first}')
    status, hit = report()
    check(status == 0 and hit and hit['cache_hit'] is True and hit['rechecked_modules'] == [],
          f'unchanged dependency graph did not hit cache: {hit}')

    edit(types, 'return "ok";', 'return "okay";')
    status, body = report()
    check(status == 0 and body and body['cache_hit'] is False and 'shape.types' in body['body_changed_modules']
          and 'shape.types' not in body['interface_changed_modules']
          and 'shape.types' in body['rechecked_modules'],
          f'dependency body change not detected: {body}')

    edit(types, 'pub fn label()', 'pub fn extra() -> I32 { return 9; }\npub fn label()')
    status, interface = report()
    check(status == 0 and interface and 'shape.types' in interface['interface_changed_modules']
          and {'shape.types', 'left.api', 'right.api', 'app'} <= set(interface['invalidated_modules']),
          f'dependency interface change did not invalidate importers: {interface}')

    edit(types, 'pub fn make(a: I32, b: I32)', 'pub fn make(a: I32, b: I32, c: I32)')
    result, incremental = h.diag(world, '--incremental')
    clean_result, clean = h.diag(world)
    check(result.returncode == 1 and incremental and incremental['diagnostics']
          and incremental['diagnostics'][0]['category'] == 'source'
          and not str(incremental['diagnostics'][0]['file']).endswith('/shape/types.l001'),
          f'breaking dependency edit was not rechecked in its importers: {result.stdout[:300]!r}')
    check(result.stdout == clean_result.stdout and result.returncode == clean_result.returncode,
          'incremental dependency diagnostics differ from a clean check')

    # An incremental build must pick up a dependency body edit in the produced binary.
    world = h.world()
    binary = h.tmp / 'incremental-build'
    first_build = h.run('build', world, '--cc', h.cc, '-o', binary, '--incremental')
    ran = subprocess.run([str(binary)], capture_output=True, timeout=30).returncode if binary.is_file() else None
    check(first_build.returncode == 0 and ran == 0, f'incremental baseline build/run failed: {ran}')
    edit(world / 'deps/base/src/main.l001', 'return 5;', 'return 6;')
    rebuilt = h.run('build', world, '--cc', h.cc, '-o', binary, '--incremental')
    ran = subprocess.run([str(binary)], capture_output=True, timeout=30).returncode if binary.is_file() else None
    check(rebuilt.returncode == 0 and ran == 17, f'dependency edit bypassed incremental build (exit {ran}, want 17)')


def native_invalidation(h):
    world = h.world()
    binary = h.tmp / 'native-incremental'
    nat = world / 'deps/nat pkg'

    def build():
        result = h.run('build', world, '--cc', h.cc, '-o', binary, '--incremental', '--dump-invalidation')
        try:
            report = json.loads(result.stdout)
        except ValueError:
            report = None
        code = subprocess.run([str(binary)], capture_output=True, timeout=30).returncode if result.returncode == 0 and binary.is_file() else None
        return report, code

    report, code = build()
    check(report is not None and report['cache_hit'] is False and code == 0, f'native baseline build failed: {report} exit {code}')
    report, code = build()
    check(report is not None and report['cache_hit'] is True and code == 0, f'unchanged native inputs missed the cache: {report} exit {code}')
    edit(nat / 'native include/nat_cfg.h', 'NAT_FACTOR 2', 'NAT_FACTOR 3')
    report, code = build()
    check(report is not None and report['cache_hit'] is False and code == 18,
          f'dependency header change was not rebuilt: {report} exit {code} (want 18)')
    edit(nat / 'native include/nat_cfg.h', 'NAT_FACTOR 3', 'NAT_FACTOR 2')
    report, code = build()
    check(report is not None and report['cache_hit'] is False and code == 0,
          f'reverted dependency header was served stale: {report} exit {code}')
    edit(nat / 'native src/one.c', '1000.0', '10.0')
    report, code = build()
    check(report is not None and report['cache_hit'] is False and code == 18,
          f'dependency native source change was not rebuilt: {report} exit {code} (want 18)')


def edit_preview_apply(h):
    world = h.world()
    target = world / 'src/main.l001'
    original = target.read_text()
    metadata = h.run('check', world, '--dump-metadata')
    try:
        item = next(x for x in json.loads(metadata.stdout)['functions'] if x['qualified_name'] == 'app.seven')
    except (ValueError, KeyError, StopIteration):
        check(False, f'metadata for package-using declaration unavailable: {metadata.stdout[:200]!r}')
        return
    base = {'schema_version': 1, 'document': 'src/main.l001', 'expected_hash': item['document_hash'],
            'symbol': 'app.seven'}
    good = 'fn seven() -> I32 { return left.api.total() + 0; }'
    bad = 'fn seven() -> I32 { return right.api.mode(); }'
    for name, request in (('preview', dict(base, replacement=good)),
                          ('apply', dict(base, replacement=good, apply=True)),
                          ('bad', dict(base, replacement=bad, apply=True))):
        (h.tmp / f'edit-{name}.json').write_text(json.dumps(request))

    def edit_run(name):
        result = h.run('edit', h.tmp / f'edit-{name}.json', world, '--json')
        try:
            return result.returncode, json.loads(result.stdout)
        except ValueError:
            return result.returncode, None

    status, report = edit_run('preview')
    check(status == 0 and report and report['status'] == 'preview' and report['applied'] is False
          and 'app' in report['rechecked_modules'] and target.read_text() == original,
          f'package-using preview wrong or modified the file: {status} {report}')
    status, report = edit_run('bad')
    check(status == 1 and report and report['status'] == 'error' and report['applied'] is False
          and report['error']['code'].startswith('L001-EDIT-') and target.read_text() == original,
          f'type-invalid package edit was not rejected cleanly: {status} {report}')
    status, report = edit_run('apply')
    check(status == 0 and report and report['status'] == 'applied' and report['applied'] is True
          and 'app' in report['rechecked_modules']
          and good in target.read_text() and target.read_text() != original,
          f'package-using apply failed: {status} {report}')
    result, data = h.diag(world)
    check(result.returncode == 0 and data and data['diagnostics'] == [], 'project no longer checks after applied edit')


def inspection(h):
    world = h.world()
    symbol = h.run('inspect', 'symbol', 'shape.types.make', world, '--json')
    try:
        data = json.loads(symbol.stdout)
        summary = data['result']['summary']
    except (ValueError, KeyError, TypeError):
        check(False, f'qualified dependency symbol not inspectable: {symbol.stdout[:300]!r} {symbol.stderr[:200]!r}')
        data = summary = None
    if summary:
        source = Path(summary['source_file'])
        span = summary['source_span']
        check(data['status'] == 'ok' and summary['qualified_name'] == 'shape.types.make' and summary['public'] is True,
              f'dependency symbol summary wrong: {summary}')
        check(source.resolve().as_posix().endswith('deps/base/src/shape/types.l001')
              and source.read_bytes()[span['start']:span['end']].startswith(b'pub fn make'),
              'dependency symbol origin does not point into the dependency file')
    callers = h.run('inspect', 'callers', 'shape.types.make', world, '--json')
    try:
        calls = json.loads(callers.stdout)['result']['callers']
    except (ValueError, KeyError, TypeError):
        calls = None
    check(calls is not None and {'left.api.total', 'app.main'} <= {c['caller'] for c in calls},
          f'cross-package callers missing: {callers.stdout[:300]!r}')
    if calls:
        check(all(b'shape.types.make(' in Path(c['source_file']).read_bytes()[c['source_span']['start']:c['source_span']['end']]
                  for c in calls), 'caller spans do not slice to the qualified call')
    layout = h.run('inspect', 'layout', 'shape.types.Pair', world, '--json')
    check(layout.returncode == 0 and '"status":"ok"' in layout.stdout.replace(' ', '').replace('\n', ''),
          f'qualified dependency layout not inspectable: {layout.stdout[:200]!r}')


def rejections(h):
    root_suffix = '/src/main.l001'
    types_suffix = '/deps/base/src/shape/types.l001'

    w = h.world()
    edit(w / 'src/main.l001', 'return 0;\n}', 'return shape.types.hidden();\n}')
    h.reject('private dependency symbol', w, (1,), ('L001-MOD-',), 'source', 'L001-MOD-008',
             root_suffix, None, "private name 'hidden'", True)

    w = h.world()
    lines = [l for l in (w / 'l001.toml').read_text().splitlines() if not l.startswith('base =')]
    (w / 'l001.toml').write_text('\n'.join(lines) + '\n')
    edit(w / 'src/main.l001', 'import base_entry;\n', '')
    edit(w / 'src/main.l001', '    if base_entry.tag() != 5 { return 17; }\n', '')
    h.reject('transitive-only package import', w, (1,), ('L001-MOD-',), 'source',
             file_suffix=root_suffix, span_has='shape.types')

    w = h.world()
    write(w, 'deps/stray/l001.toml', manifest('stray'))
    write(w, 'deps/stray/src/main.l001', entry('stray_entry'))
    write(w, 'deps/stray/src/stray/api.l001', 'module stray.api;\npub fn one() -> I32 { return 1; }\n')
    edit(w / 'src/main.l001', 'import std.text;', 'import std.text;\nimport stray.api;')
    h.reject('undeclared package on disk', w, (1,), ('L001-MOD-',), 'source',
             file_suffix=root_suffix, span_has='stray.api')

    w = h.world()
    edit(w / 'deps/left/src/left/api.l001', 'import shape.types;',
         'import shape.types;\nimport nat.ffi;')
    h.reject('dependency imports package it did not declare', w, (1,), ('L001-MOD-',), 'source',
             file_suffix='/deps/left/src/left/api.l001', span_has='nat.ffi')

    w = h.world()
    edit(w / 'deps/base/src/shape/types.l001', 'return Pair { a: a, b: b };', 'return Pair { a: a, b: b +; };')
    h.reject('syntax error in dependency', w, (1,), ('L001-SYN-',), 'source', file_suffix=types_suffix, span_has=';')

    w = h.world()
    edit(w / 'deps/base/src/shape/types.l001', 'pub fn label()',
         'pub fn noisy() -> Unit { std.console.print_text(&"x"); return; }\npub fn label()')
    h.reject('effect error mapped into dependency', w, (1,), ('L001-EFFECT-',), 'source', 'L001-EFFECT-002',
             types_suffix, 'print_text')

    w = h.world()
    edit(w / 'src/main.l001', 'fn main() -> I32 !{ffi} {', 'fn main() -> I32 {')
    h.reject('dependency effect not hidden by package boundary', w, (1,), ('L001-EFFECT-',), 'source',
             'L001-EFFECT-002', root_suffix, 'nat.ffi.doubled')

    w = h.world()
    edit(w / 'deps/base/src/shape/types.l001', 'import std.console;', 'import std.console;\nimport shape.absent;')
    h.reject('dependency imports missing source', w, (1,), ('L001-MOD-',), 'source', 'L001-MOD-001',
             message_has='shape.absent')

    w = h.world()
    write(w, 'deps/base/src/shape/extra.l001', 'module shape.extra;\nimport shape.types;\npub fn one() -> I32 { return 1; }\n')
    edit(w / 'deps/base/src/shape/types.l001', 'import std.console;', 'import std.console;\nimport shape.extra;')
    h.reject('import cycle inside dependency', w, (1,), ('L001-MOD-',), 'source', 'L001-MOD-004')

    w = h.world()
    edit(w / 'deps/base/src/shape/types.l001', 'module shape.types;', 'module shape.wrong;')
    h.reject('dependency module path mismatch', w, (1,), ('L001-MOD-',), 'source', 'L001-MOD-003', types_suffix)

    w = h.world()
    (w / 'deps/left/l001.toml').write_text(manifest('left', {'base': '../base', 'right': '../right'}))
    (w / 'deps/right/l001.toml').write_text(manifest('right', {'base': '../base', 'left': '../left'}))
    h.reject('package dependency cycle', w, (2,), ('L001-CONFIG-',), 'configuration', 'L001-CONFIG-006')

    w = h.world()
    (w / 'deps/left/src/main.l001').unlink()
    h.reject('dependency entry source missing', w, (2,), ('L001-CONFIG-',), 'configuration')

    w = h.world()
    edit(w / 'deps/left/l001.toml', 'name = "left"', 'name = "different"')
    h.reject('dependency declares another project name', w, (2,), ('L001-CONFIG-',), 'configuration',
             message_has="dependency 'left' declares project 'different'")

    w = h.world()
    write(w, 'outside.c', '#include "l001_modules.h"\n')
    edit(w / 'deps/nat pkg/l001.toml', 'native src/one.c', '../../outside.c')
    h.reject('dependency native path escapes its package', w, (2,), ('L001-CONFIG-',), 'configuration', 'L001-CONFIG-004')

    # Collisions use the selected codes: MOD-002 (source) and CONFIG-003 (configuration).
    w = h.world()
    write(w, 'deps/left/src/shape/types.l001', 'module shape.types;\npub fn dup() -> I32 { return 1; }\n')
    h.reject('same module name in two packages', w, (1,), ('L001-MOD-002',), 'source', 'L001-MOD-002')

    w = h.world()
    write(w, 'deps/left/src/shape/Types.l001', 'module shape.Types;\npub fn dup() -> I32 { return 1; }\n')
    edit(w / 'src/main.l001', 'import shape.types;', 'import shape.types;\nimport shape.Types;')
    h.reject('case-fold module collision across packages', w, (1,), ('L001-MOD-002',), 'source', 'L001-MOD-002')

    w = h.world()
    (w / 'deps/left/src/main.l001').write_text(entry('app'))
    h.reject('dependency entry alias collides with root entry', w, (1,), ('L001-MOD-002',), 'source', 'L001-MOD-002')

    w = h.world()
    write(w, 'deps/base2/l001.toml', manifest('base'))
    write(w, 'deps/base2/src/main.l001', entry('base_two_entry'))
    write(w, 'deps/base2/src/other/types.l001', 'module other.types;\npub fn one() -> I32 { return 1; }\n')
    (w / 'deps/right/l001.toml').write_text(manifest('right', {'base': '../base2'}))
    h.reject('distinct roots claiming one package name', w, (2,), ('L001-CONFIG-003',), 'configuration', 'L001-CONFIG-003')

    # A rejected build leaves no artifact.
    w = h.world()
    edit(w / 'deps/base/src/shape/types.l001', 'return Pair { a: a, b: b };', 'return Pair { a: a, b: b +; };')
    out = h.tmp / 'rejected-build'
    built = h.run('build', w, '--cc', h.cc, '-o', out)
    check(built.returncode == 1 and not out.exists() and not Path(str(out) + '.c').exists(),
          f'rejected dependency build left artifacts or wrong status {built.returncode}')


def integration_edges(h):
    initialized = h.tmp / 'initialized'
    initialized.mkdir()
    modules = {}
    for name in ('app-demo', 'app_demo', 'fn', 'std'):
        created = h.run('init', name, cwd=initialized)
        source = initialized / name / 'src/main.l001'
        found = re.search(r'^module ([A-Za-z_][A-Za-z0-9_]*);', source.read_text()) if source.is_file() else None
        check(created.returncode == 0 and found is not None,
              f'init did not generate a valid module for {name}: {created.stderr}')
        if found:
            modules[name] = found.group(1)
    check(len(set(modules.values())) == 4, f'initialized package modules collide: {modules}')
    app, library = initialized / 'app-demo', initialized / 'app_demo'
    with (app / 'l001.toml').open('a') as stream:
        stream.write('\n[dependencies]\napp_demo = { path = "../app_demo" }\n')
    with (library / 'src/main.l001').open('a') as stream:
        stream.write('\npub fn value() -> I32 { return 7; }\n')
    module = modules['app_demo']
    root_source = app / 'src/main.l001'
    template = root_source.read_text()
    if not check(template.count('\n\nfn main') == 1 and template.count('return 0;') == 1,
                 'init template probe would not insert the dependency call'):
        return
    root_source.write_text(template.replace('\n\nfn main', f'\nimport {module};\n\nfn main')
                           .replace('return 0;', f'return {module}.value() - 7;'))
    check(f'import {module};' in root_source.read_text() and f'{module}.value() - 7' in root_source.read_text(),
          'initialized-package execution does not actually call the dependency')
    for profile in ('debug', 'release'):
        binary = h.tmp / ('initialized-' + profile)
        built = h.run('build', app, '--cc', h.cc, '-o', binary,
                      *(['--release'] if profile == 'release' else []))
        ran = subprocess.run([str(binary)], capture_output=True, timeout=30) if built.returncode == 0 else None
        check(ran is not None and ran.returncode == 0,
              f'{profile}: separately initialized packages do not build/run: {built.stderr}')

    # Shared external include roots must not duplicate JSON keys or lose their origin.
    world = h.world()
    shared = h.tmp / 'shared external headers'
    shared.mkdir()
    (shared / 'shared.h').write_text('#define SHARED_VALUE 1\n')
    for name in ('left', 'right'):
        owner = world / 'deps' / name
        relative = Path(os.path.relpath(shared, owner)).as_posix()
        (owner / 'l001.toml').write_text(manifest(name, {'base': '../base'}, {
            'external_roots': [relative], 'include_dirs': [relative]}))
    binary = h.tmp / 'shared-includes'
    built = h.run('build', world, '--cc', h.cc, '-o', binary)
    check(built.returncode == 0, f'shared external includes failed: {built.stderr}')

    def unique_object(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError(f'duplicate JSON key: {key}')
            result[key] = value
        return result

    meta = json.loads(Path(str(binary) + '.build.json').read_text(), object_pairs_hook=unique_object)
    hashes = meta['native_input_hashes']
    check(shared.resolve().as_posix() in hashes and '' not in hashes,
          f'external include root has no absolute metadata key: {hashes}')
    check(sum(Path(key) == shared.resolve() for key in hashes) == 1,
          'shared external include root is not represented exactly once')

    # The same C source in two distinct packages fails before emission/linking.
    world = h.world()
    (world / 'deps/left/l001.toml').write_text(manifest('left', {'base': '../base'}, {
        'external_roots': ['../nat pkg/native src'], 'sources': ['../nat pkg/native src/two.c']}))
    h.reject('duplicate native source across packages', world, (2,), ('L001-CONFIG-',),
             'configuration', 'L001-CONFIG-003', message_has='multiple packages')

    world = h.world()
    write(world, 'deps/base2/l001.toml', manifest('base'))
    write(world, 'deps/base2/src/main.l001', entry('other_base'))
    (world / 'deps/right/l001.toml').write_text(manifest('right', {'base': '../base2'}))
    rejected = h.run('fmt', world, '--check', '--diagnostics', 'json')
    report = json.loads(rejected.stdout)
    check(rejected.returncode == 2 and report['diagnostics'][0]['code'] == 'L001-CONFIG-003',
          f'formatter bypassed package-name validation: {report}')

    world = h.world()
    write(world, 'deps/base/src/shape/invalid.name.l001', 'module shape.invalid.name;\n')
    h.reject('dotted filename is not a module path', world, (1,), ('L001-MOD-',), 'source', 'L001-MOD-003')

    # A diamond needs both parents before the shared archive: its two members
    # resolve different parents, so one-pass linking catches preorder traversal.
    world = h.world()
    ar = shutil.which('ar')
    if not check(ar is not None, 'ar is required for static-library package order regressions'):
        return
    definitions = {
        'base_l': 'int package_base_l(void) { return 20; }\n',
        'base_r': 'int package_base_r(void) { return 22; }\n',
        'left': 'extern int package_base_l(void); int package_left(void) { return package_base_l(); }\n',
        'right': 'extern int package_base_r(void); int package_right(void) { return package_base_r(); }\n',
    }
    for name, text in definitions.items():
        source = h.tmp / (name + '.c')
        source.write_text(text)
        result = subprocess.run([h.cc, '-std=c17', '-c', str(source), '-o', str(h.tmp / (name + '.o'))],
                                capture_output=True, timeout=30)
        check(result.returncode == 0, f'archive member compilation failed: {name} {result.stderr!r}')
    for name, members in (('base', ('base_l', 'base_r')), ('left', ('left',)), ('right', ('right',))):
        owner = world / 'deps' / name
        (owner / 'native').mkdir()
        archive = owner / 'native' / ('lib' + name + '.a')
        result = subprocess.run([ar, 'rcs', str(archive), *(str(h.tmp / (m + '.o')) for m in members)],
                                capture_output=True, timeout=30)
        check(result.returncode == 0, f'archive creation failed: {name} {result.stderr!r}')
        deps = {'base': '../base'} if name != 'base' else None
        (owner / 'l001.toml').write_text(manifest(name, deps, {'libraries': ['native/' + archive.name]}))
    source = world / 'src/main.l001'
    source.write_text(source.read_text().replace('fn main()',
        'extern "C" fn package_left() -> I32 !{ffi};\n'
        'extern "C" fn package_right() -> I32 !{ffi};\nfn main()')
        .replace('    return 0;\n}',
                 '    if package_left() + package_right() != 42 { return 19; }\n    return 0;\n}'))
    for profile in ('debug', 'release'):
        binary = h.tmp / ('archive-diamond-' + profile)
        built = h.run('build', world, '--cc', h.cc, '-o', binary,
                      *(['--release'] if profile == 'release' else []))
        ran = subprocess.run([str(binary)], capture_output=True, timeout=30) if built.returncode == 0 else None
        check(ran is not None and ran.returncode == 0,
              f'{profile}: diamond archive build/execution failed: {built.stderr}')
        if built.returncode == 0:
            flags = json.loads(Path(str(binary) + '.build.json').read_text())['flags']
            positions = {name: [i for i, value in enumerate(flags) if value.endswith('/lib' + name + '.a')]
                         for name in ('left', 'right', 'base')}
            check(all(len(values) == 1 for values in positions.values())
                  and positions['left'][0] < positions['base'][0]
                  and positions['right'][0] < positions['base'][0],
                  f'{profile}: native package order/deduplication wrong: {positions}')


def lexical_prefixes(h):
    def world(source):
        project = h.world()
        write(project, 'deps/base/src/pair.l001', 'module pair;\npub fn x() -> I32 { return 4; }\n')
        write(project, 'deps/base/src/pair/q.l001', 'module pair.q;\npub fn a() -> I32 { return 5; }\n')
        write(project, 'src/main.l001', source)
        return project

    source = '''module app;
record P { a: I32 }
record Nested { q: P }
fn parameter(pair: P) -> I32 { return pair.a; }
fn deep(pair: Nested) -> I32 { return pair.q.a; }
fn local() -> I32 { let pair: P = P { a: 0 }; return pair.a; }
fn mutable() -> I32 { var pair: P = P { a: 9 }; pair.a = 0; return pair.a; }
fn payload() -> I32 {
    let choice: Option<P> = Some(P { a: 0 });
    match choice {
        Some(pair) => { return pair.a; },
        None => { return 1; },
    }
}
fn main() -> I32 {
    if parameter(P { a: 0 }) != 0 { return 1; }
    if deep(Nested { q: P { a: 0 } }) != 0 { return 2; }
    if local() != 0 { return 3; }
    if mutable() != 0 { return 4; }
    if payload() != 0 { return 5; }
    return 0;
}
'''
    project = world(source)
    for profile in ('debug', 'release'):
        binary = h.tmp / ('lexical-' + profile)
        built = h.run('build', project, '--cc', h.cc, '-o', binary,
                      *(['--release'] if profile == 'release' else []))
        ran = subprocess.run([str(binary)], capture_output=True, timeout=30) if built.returncode == 0 else None
        check(ran is not None and ran.returncode == 0,
              f'{profile}: unrelated dependency modules capture local places: {built.stderr}')
    for label, body in (
        ('genuine unimported module', 'return pair.x();'),
        ('expired block local', '{ let pair: P = P { a: 0 }; let value: I32 = pair.a; } return pair.x();'),
        ('before local declaration', 'let value: I32 = pair.x(); let pair: P = P { a: 0 }; return value;'),
        ('binding initializer outside own scope', 'let pair: P = P { a: pair.x() }; return pair.a;'),
    ):
        project = world('module app;\nrecord P { a: I32 }\nfn main() -> I32 { ' + body + ' }\n')
        h.reject(label, project, (1,), ('L001-MOD-',), 'source', 'L001-MOD-006',
                 file_suffix='/src/main.l001', span_has='pair')
    project = world('module app;\nfn main() -> I32 { for pair in 0 .. 1 { '
                    'let value: I32 = pair.x; } return 0; }\n')
    h.reject('loop local is not a module path', project, (1,), ('L001-CHECK-',), 'source', 'L001-CHECK-001',
             span_has='pair.x', message_has='field access requires a record value')


def main():
    if not __debug__:
        raise SystemExit('local package checks require checks to run; Python -O is not permitted')
    parser = argparse.ArgumentParser()
    parser.add_argument('--compiler', type=Path, required=True)
    parser.add_argument('--cc', required=True)
    args = parser.parse_args()
    if not (args.compiler.is_file() and os.access(args.compiler, os.X_OK)):
        raise SystemExit(f'supplied compiler is not an executable file: {args.compiler}')
    with tempfile.TemporaryDirectory(prefix='l001-local-packages-') as folder:
        harness = Harness(args.compiler.resolve(), args.cc, folder)
        for scenario in (positive, caches, native_invalidation, edit_preview_apply, inspection, rejections, integration_edges, lexical_prefixes):
            try:
                scenario(harness)
            except Exception:
                check(False, f'{scenario.__name__} raised:\n{traceback.format_exc()}')
    if FAILURES or CASES == 0:
        for message in FAILURES:
            print('FAIL:', message, file=sys.stderr)
        print(f'{len(FAILURES)} of {CASES} local package checks failed', file=sys.stderr)
        raise SystemExit(1)
    print('Local package imports, diagnostics, caches, inspection and native inputs passed')
    print(f'L001_CASES={CASES}')


if __name__ == '__main__':
    main()
