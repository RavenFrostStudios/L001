#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Counted regressions for constant metadata v2, inspection v2 and constant edits; offline.

Every check goes through check(), which counts it once and records failures
without relying on assert statements (so python -O cannot remove them).
Contract under test: `check --dump-metadata --metadata-version 2` adds a constants
array; `inspect symbol CONST --metadata-version 2` returns inspection-v2; v1 output
and identities are unchanged; `edit` (edit-v1 request/response) supports constants.
"""
import argparse
import json
import os
from pathlib import Path
import re
import struct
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
HEX16 = re.compile(r'^[0-9a-f]{16}$')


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


# Entry module with a private constant, public scalar constants and users of them.
ENTRY = '''module app;
import app.shared;

const BASE: I32 = 3;
pub const LIMIT: I32 = BASE * 2 + 1;
pub const WIDE: I64 = 9000000000;
pub const FLAG: Bool = true;
pub record Pair { a: I32, b: I32 }

pub fn use_limit() -> I32 { return LIMIT; }
pub fn use_shared() -> I32 { return app.shared.CAP + 1; }
fn main() -> I32 { return use_limit() - 7; }
'''
SHARED = '''module app.shared;

pub const CAP: I32 = 40;
'''
BASE_LIB = '''module shape.cfg;

pub const SIDE: I32 = 4;
pub const AREA: I32 = SIDE * SIDE;
'''
PKG_ROOT = '''module app;
import shape.cfg;

pub fn area() -> I32 { return shape.cfg.AREA; }
fn main() -> I32 { return area() - 16; }
'''


class Harness:
    def __init__(self, compiler, tmp):
        self.compiler = str(compiler)
        self.tmp = Path(tmp)
        self.fresh = 0

    def next(self, prefix):
        self.fresh += 1
        return self.tmp / f'{prefix}-{self.fresh}'

    def project(self, entry=ENTRY, shared=SHARED):
        root = self.next('proj')
        write(root, 'l001.toml', manifest('proj'))
        write(root, 'src/main.l001', entry)
        if shared is not None:
            write(root, 'src/app/shared.l001', shared)
        return root

    def package_world(self):
        root = self.next('world')
        write(root, 'l001.toml', manifest('app', {'base': 'deps/base'}))
        write(root, 'src/main.l001', PKG_ROOT)
        write(root, 'deps/base/l001.toml', manifest('base'))
        write(root, 'deps/base/src/main.l001', 'module base_entry;\npub fn tag() -> I32 { return 5; }\nfn main() -> I32 { return 0; }\n')
        write(root, 'deps/base/src/shape/cfg.l001', BASE_LIB)
        return root

    def run(self, *args):
        return subprocess.run([self.compiler, *map(str, args)], capture_output=True,
                              text=True, timeout=180, cwd=self.tmp)

    def json_of(self, result):
        try:
            return json.loads(result.stdout)
        except ValueError:
            return None

    def schema_exists(self, schema):
        return (SCHEMA_DIR / f'{schema}.json').is_file()

    def validate(self, schema, label, text):
        """Count one check: text satisfies schemas/<schema>.json (e.g. 'symbol-metadata-v2').

        A schema that is not in the repository yet is not silently passed: the check fails.
        """
        self.fresh += 1
        folder = self.tmp / 'schemas'
        folder.mkdir(exist_ok=True)
        path = folder / f'schema-{self.fresh}.json'
        path.write_text(text)
        if not (SCHEMA_DIR / f'{schema}.json').is_file():
            return check(False, f'{label}: schema {schema}.json is missing from {SCHEMA_DIR}')
        done = subprocess.run([sys.executable, str(VALIDATOR), str(SCHEMA_DIR / f'{schema}.json'), str(path)],
                              capture_output=True, text=True, timeout=60)
        return check(done.returncode == 0,
                     f'{label}: output violates {schema} schema: {done.stderr[-300:]!r} {text[:200]!r}')

    def metadata(self, path, version=None, *extra):
        argv = ['check', path, '--dump-metadata', *extra]
        if version is not None:
            argv += ['--metadata-version', str(version)]
        result = self.run(*argv)
        return result, self.json_of(result)

    def inspect(self, kind, name, path, *extra, version=2):
        argv = ['inspect', kind, name, path, *extra, '--json']
        if version is not None:
            argv += ['--metadata-version', str(version)]
        result = self.run(*argv)
        return result, self.json_of(result)


def by_name(items):
    return {x.get('qualified_name'): x for x in items or []}


def span_text(entry):
    span, location = entry.get('source_span'), entry.get('source_file')
    if not span or not location or not Path(location).is_file():
        return b''
    return Path(location).read_bytes()[span['start']:span['end']]


def usage_rejected(h, label, argv):
    """--metadata-version misuse: exit 2, configuration L001-CLI-001, schema-valid diagnostics."""
    result = h.run(*argv, '--diagnostics', 'json')
    data = h.json_of(result)
    h.validate('diagnostics-v1', f'{label} diagnostics', result.stdout)
    first = (data or {}).get('diagnostics', [{}])[0] if data and data.get('diagnostics') else {}
    check(result.returncode == 2 and data is not None and data.get('status') == 2
          and first.get('code') == 'L001-CLI-001' and first.get('category') == 'configuration'
          and 'metadata-version' in first.get('message', ''),
          f'{label}: wanted exit 2 / L001-CLI-001 configuration, got {result.returncode} {result.stdout[:200]!r} {result.stderr[:100]!r}')


def cli_options(h):
    path = h.project()
    for version in ('1', '2'):
        result, data = h.metadata(path, version)
        check(result.returncode == 0 and data is not None, f'--metadata-version {version} dump failed: {result.stderr[:200]!r}')
    # Repeated options follow the last-value-wins convention (like --cc and --kind).
    first_one = h.run('check', path, '--dump-metadata', '--metadata-version', '1', '--metadata-version', '2')
    first_two = h.run('check', path, '--dump-metadata', '--metadata-version', '2', '--metadata-version', '1')
    plain_v1, plain_v2 = h.metadata(path, 1)[0], h.metadata(path, 2)[0]
    check(first_one.returncode == 0 and first_one.stdout == plain_v2.stdout,
          'repeated --metadata-version 1 then 2 must equal a single 2')
    check(first_two.returncode == 0 and first_two.stdout == plain_v1.stdout,
          'repeated --metadata-version 2 then 1 must equal a single 1')
    check(h.run('check', path, '--dump-metadata', '--metadata-version', '2', '--metadata-version', '9').returncode == 2,
          'a bad final repeated --metadata-version value must still be rejected')
    for bad in ('0', '3', '-1', 'two', '', '2.0', '02', '1 '):
        usage_rejected(h, f'bad version {bad!r}', ['check', path, '--dump-metadata', '--metadata-version', bad])
    usage_rejected(h, 'missing version value', ['check', path, '--dump-metadata', '--metadata-version'])
    # Without a command that can use it, any value is rejected before work is done.
    usage_rejected(h, 'plain check', ['check', path, '--metadata-version', '2'])
    usage_rejected(h, 'plain check version 1', ['check', path, '--metadata-version', '1'])
    usage_rejected(h, 'dump-interfaces', ['check', path, '--dump-interfaces', '--metadata-version', '2'])
    usage_rejected(h, 'dump-invalidation', ['check', path, '--incremental', '--dump-invalidation', '--metadata-version', '2'])
    usage_rejected(h, 'emit', ['emit', path, '--kind', 'mir', '--metadata-version', '2'])
    usage_rejected(h, 'build', ['build', path, '-o', h.tmp / 'never', '--metadata-version', '2'])
    check(not (h.tmp / 'never').exists(), 'build with --metadata-version left an artifact')
    usage_rejected(h, 'fmt', ['fmt', '--check', path, '--metadata-version', '2'])
    request = h.tmp / 'noop.json'
    request.write_text('{}')
    # edit reports option misuse in its own edit-response envelope (exit 1, L001-EDIT-001), as for any bad edit usage.
    done = h.run('edit', request, path, '--metadata-version', '2', '--json')
    h.validate('edit-response-v1', 'edit with --metadata-version', done.stdout)
    report = h.json_of(done)
    check(done.returncode == 1 and report and report['status'] == 'error' and report['applied'] is False
          and report['error']['code'] == 'L001-EDIT-001', f'edit accepted --metadata-version: {done.stdout[:200]!r}')
    usage_rejected(h, 'inspect bad version', ['inspect', 'symbol', 'app.use_limit', path, '--metadata-version', '3'])
    usage_rejected(h, 'inspect missing value', ['inspect', 'symbol', 'app.use_limit', path, '--metadata-version'])


def v1_preserved(h):
    path = h.project()
    default, default_data = h.metadata(path)
    explicit, explicit_data = h.metadata(path, 1)
    check(default.returncode == 0 and default.stdout == explicit.stdout and default_data is not None,
          'explicit --metadata-version 1 differs from default output')
    h.validate('symbol-metadata-v1', 'default metadata', default.stdout)
    h.validate('symbol-metadata-v1', 'explicit v1 metadata', explicit.stdout)
    check(default_data is not None and default_data['schema_version'] == 1 and 'constants' not in default_data,
          'v1 metadata gained a constants key or changed its schema_version')
    v2, v2_data = h.metadata(path, 2)
    h.validate('symbol-metadata-v2', 'v2 metadata', v2.stdout)
    check(v2.returncode == 0 and v2_data is not None and v2_data.get('schema_version') == 2,
          f'v2 metadata missing or wrong schema_version: {v2.stdout[:120]!r} {v2.stderr[:120]!r}')
    if default_data and v2_data:
        for key in ('functions', 'types'):
            old, new = by_name(default_data[key]), by_name(v2_data.get(key))
            check(set(old) == set(new) and key in v2_data,
                  f'v2 {key} set differs from v1: {sorted(set(old) ^ set(new))}')
            for name, item in old.items():
                other = new.get(name, {})
                check(all(other.get(field) == item.get(field)
                          for field in ('symbol_id', 'file_id', 'document_hash', 'source_span')),
                      f'v2 changed identity of {name}')
        check(by_name(default_data['functions']).keys() >= {'app.use_limit', 'app.main', 'app.use_shared'},
              'v1 fixture functions missing')
        # Interface of a module without constants stays a v1 hash across versions' function items.
        check(isinstance(default_data['module_interfaces'], list) and default_data['module_interfaces'],
              'v1 module_interfaces missing')
    # Constants are still absent from v1 inspection, with or without an explicit version.
    for version in (None, 1):
        result, data = h.inspect('symbol', 'app.LIMIT', path, version=version)
        check(result.returncode != 0 and data is not None and data.get('status') == 'error'
              and data.get('result') is None and data['error']['code'].startswith('L001-'),
              f'v1 inspect of a constant must stay unsupported (version {version}): {result.stdout[:200]!r}')
        h.validate('inspection-v1', f'v1 constant query error (version {version})', result.stdout)
    # v1 function inspection is unchanged.
    result, data = h.inspect('symbol', 'app.use_limit', path, version=None)
    check(result.returncode == 0 and data and data['status'] == 'ok' and data['schema_version'] == 1
          and data['result']['summary']['kind'] == 'function', 'v1 function inspection changed')
    h.validate('inspection-v1', 'v1 function inspection', result.stdout)


def v2_metadata(h):
    path = h.project()
    result, data = h.metadata(path, 2)
    if not check(data is not None and isinstance(data.get('constants'), list), f'v2 constants array missing: {result.stdout[:200]!r}'):
        return
    constants = by_name(data['constants'])
    check({'app.BASE', 'app.LIMIT', 'app.WIDE', 'app.FLAG', 'app.shared.CAP'} <= set(constants),
          f'v2 constants incomplete: {sorted(constants)}')
    check(len(data['constants']) == len(constants), 'duplicate constants in v2 metadata')
    expected = {'app.BASE': ('I32', '3', False), 'app.LIMIT': ('I32', '7', True),
                'app.WIDE': ('I64', '9000000000', True), 'app.FLAG': ('Bool', 'true', True),
                'app.shared.CAP': ('I32', '40', True)}
    functions = by_name(data.get('functions'))
    types = by_name(data.get('types'))
    seen_ids = set()
    for name, (kind, value, public) in expected.items():
        item = constants.get(name, {})
        check(item.get('public') is public, f'{name}: public flag {item.get("public")!r}')
        check(HEX16.match(str(item.get('symbol_id'))) and item['symbol_id'] not in seen_ids,
              f'{name}: symbol_id {item.get("symbol_id")!r} missing or duplicated')
        seen_ids.add(item.get('symbol_id'))
        check(not ({item.get('symbol_id')} & ({x['symbol_id'] for x in functions.values()} |
                                              {x['symbol_id'] for x in types.values()})),
              f'{name}: constant id collides with a function/type id')
        check(all(HEX16.match(str(item.get(f))) for f in ('document_hash', 'interface_hash', 'body_hash')),
              f'{name}: hashes missing: {[item.get(f) for f in ("document_hash", "interface_hash", "body_hash")]}')
        short = name.rsplit('.', 1)[1]
        text = span_text(item)
        check(short.encode() in text and text.rstrip().endswith(b';'),
              f'{name}: source span does not cover the declaration: {text!r}')
        signature = item.get('signature', '')
        check(short in signature and kind in signature and '=' not in signature and '*' not in signature,
              f'{name}: signature {signature!r} must name the type but exclude the initializer')
        constant = item.get('constant')
        check(constant == {'type': kind, 'value': value},
              f'{name}: constant info {constant!r} != {{type: {kind!r}, value: {value!r}}}')
        check(item.get('status') == {'check': 'passed', 'test': 'not_run', 'proof': 'not_requested'},
              f'{name}: status slots {item.get("status")!r} must not claim test or proof')
    # The interface hash of the module reflects constant initializers and folded values.
    interfaces = {x['module']: x['interface_hash'] for x in data['module_interfaces']}
    check({'app', 'app.shared'} <= set(interfaces), f'v2 module_interfaces incomplete: {interfaces}')
    # Interface hash changes with folded value; body hash with initializer text.
    base_hash = constants['app.LIMIT']['interface_hash']
    base_body = constants['app.LIMIT']['body_hash']
    base_id = constants['app.LIMIT']['symbol_id']
    entry = path / 'src/main.l001'
    entry.write_text(ENTRY.replace('BASE * 2 + 1', 'BASE * 2 + 2'))
    _, changed = h.metadata(path, 2)
    item = by_name((changed or {}).get('constants')).get('app.LIMIT', {})
    check(item.get('constant') == {'type': 'I32', 'value': '8'} and item.get('symbol_id') == base_id
          and item.get('body_hash') != base_body and item.get('interface_hash') != base_hash,
          f'changing an initializer must change body/interface hashes but keep identity: {item}')
    # Same folded value, different initializer text: body hash and module interface (initializer
    # participates in the interface) change; identity and folded value do not.
    entry.write_text(ENTRY.replace('BASE * 2 + 1', '2 * BASE + 1'))
    _, same_value = h.metadata(path, 2)
    item = by_name((same_value or {}).get('constants')).get('app.LIMIT', {})
    check(item.get('constant') == {'type': 'I32', 'value': '7'} and item.get('symbol_id') == base_id
          and item.get('body_hash') != base_body,
          f'rewritten initializer with equal value: {item}')
    new_interfaces = {x['module']: x['interface_hash'] for x in (same_value or {}).get('module_interfaces', [])}
    check(new_interfaces.get('app') != interfaces['app'], 'v2 module interface ignored an initializer rewrite')
    # Public constant depending on a private one: private change shows through the v2 interface only.
    entry.write_text(ENTRY)
    old_v1, _ = h.metadata(path)
    old_v1_data = json.loads(old_v1.stdout)
    entry.write_text(ENTRY.replace('const BASE: I32 = 3;', 'const BASE: I32 = 4;'))
    _, v2_after = h.metadata(path, 2)
    v1_after = json.loads(h.metadata(path)[0].stdout)
    new_v2 = {x['module']: x['interface_hash'] for x in (v2_after or {}).get('module_interfaces', [])}
    check(new_v2.get('app') != interfaces['app'],
          'public constant depending on a private constant did not change the v2 module interface hash')
    check(by_name((v2_after or {}).get('constants')).get('app.LIMIT', {}).get('constant', {}).get('value') == '9',
          'folded value of dependent public constant not updated')
    check(v1_after['module_interfaces'] == old_v1_data['module_interfaces'],
          'v1 module interface hash changed when only a private constant value changed')
    v1_modules = {x['module']: x['interface_hash'] for x in old_v1_data['module_interfaces']}
    check(all(interfaces[m] != v1_modules[m] for m in v1_modules if m in interfaces),
          'v2 module interface hashes must use a domain distinct from v1')
    check([(f['qualified_name'], f['interface_hash']) for f in v1_after['functions']]
          == [(f['qualified_name'], f['interface_hash']) for f in old_v1_data['functions']],
          'v1 function interface hashes changed with a constant')
    # Library mode and --library check agree.
    lib = h.project('module lib;\npub const LIMIT: I32 = 7;\npub fn f() -> I32 { return LIMIT; }\n', shared=None)
    result, data = h.metadata(lib, 2, '--library')
    h.validate('symbol-metadata-v2', 'library v2 metadata', result.stdout)
    check(result.returncode == 0 and data and 'lib.LIMIT' in by_name(data.get('constants')),
          f'library v2 metadata lacks lib.LIMIT: {result.stdout[:200]!r} {result.stderr[:200]!r}')


def value_formats(h):
    """Folded value strings: decimal integers, true/false, unit, round-trippable finite floats."""
    source = ('module app;\npub const HALF: F64 = 0.5;\npub const NEG: F64 = -0.0;\n'
              'pub const THIRD: F64 = 1.0 / 3.0;\npub const TENTH: F64 = 0.1;\n'
              'pub const MIN: I64 = -9223372036854775808;\npub const MAX: I64 = 9223372036854775807;\n'
              'pub const NO: Bool = false;\npub const NIL: Unit = ();\n'
              'fn main() -> I32 { return 0; }\n')
    path = h.project(source, shared=None)
    result, data = h.metadata(path, 2)
    h.validate('symbol-metadata-v2', 'value format metadata', result.stdout)
    constants = by_name((data or {}).get('constants'))
    check(result.returncode == 0 and len(constants) == 8, f'value format constants missing: {sorted(constants)} {result.stderr[:200]!r}')
    exact = {'app.MIN': ('I64', '-9223372036854775808'), 'app.MAX': ('I64', '9223372036854775807'),
             'app.NO': ('Bool', 'false'), 'app.NIL': ('Unit', 'unit')}
    for name, (kind, value) in exact.items():
        check(constants.get(name, {}).get('constant') == {'type': kind, 'value': value},
              f'{name}: constant info {constants.get(name, {}).get("constant")!r}')
    for name, wanted in {'app.HALF': 0.5, 'app.THIRD': 1.0 / 3.0, 'app.TENTH': 0.1}.items():
        info = constants.get(name, {}).get('constant') or {}
        check(info.get('type') == 'F64' and isinstance(info.get('value'), str) and float(info['value']) == wanted,
              f'{name}: float value does not round-trip exactly: {info!r}')
    info = constants.get('app.NEG', {}).get('constant') or {}
    check(info.get('type') == 'F64' and isinstance(info.get('value'), str) and float(info['value']) == 0.0
          and info['value'].startswith('-'), f'negative zero lost its sign: {info!r}')
    # The same strings appear through inspection.
    result, data = h.inspect('symbol', 'app.NIL', path)
    check(((data or {}).get('result') or {}).get('summary', {}).get('constant') == {'type': 'Unit', 'value': 'unit'},
          f'inspect of a Unit constant: {result.stdout[:200]!r}')
    # The shipped example works end to end.
    example = ROOT / 'examples' / 'constant_tools'
    if check(example.is_dir(), 'examples/constant_tools is missing'):
        result, data = h.metadata(example, 2)
        h.validate('symbol-metadata-v2', 'example metadata', result.stdout)
        result, data = h.inspect('symbol', 'limits.LIMIT', example, '--body')
        summary = ((data or {}).get('result') or {}).get('summary', {})
        check(result.returncode == 0 and summary.get('constant') == {'type': 'I32', 'value': '42'}
              and data['result']['body'] == 'BASE + 2', f'example constant inspection: {result.stdout[:300]!r}')


def f32_round(text):
    """Independent reference: nearest IEEE binary32 of a decimal literal, via struct."""
    return struct.unpack('<f', struct.pack('<f', float(text)))[0]


def f32_bits(value):
    return struct.pack('<f', value)


def numeric_formats(h):
    """Width boundaries and F32 rounding, checked against independent references."""
    integers = {
        'U8M': ('U8', 255), 'U16M': ('U16', 65535), 'U32M': ('U32', 4294967295),
        'U64M': ('U64', 18446744073709551615), 'USZ': ('USize', 18446744073709551615),
        'U8Z': ('U8', 0), 'U64Z': ('U64', 0),
        'I8N': ('I8', -128), 'I8X': ('I8', 127), 'I16N': ('I16', -32768), 'I16X': ('I16', 32767),
        'I32N': ('I32', -2147483648), 'I32X': ('I32', 2147483647),
        'I64N': ('I64', -9223372036854775808), 'I64X': ('I64', 9223372036854775807),
    }
    floats = {'F32A': '0.1', 'F32B': '16777217.0', 'F32C': '3.4028234e38', 'F32D': '1.0e-45',
              'F32E': '3.0e-39', 'F32H': '0.5', 'F32T': '1.0e-10', 'F32N': '-0.0', 'F32M': '-3.4028234e38'}
    lines = ['module app;']
    lines += [f'pub const {name}: {kind} = {value};' for name, (kind, value) in integers.items()]
    lines += [f'pub const {name}: F32 = {text};' for name, text in floats.items()]
    lines.append('fn main() -> I32 { return 0; }')
    path = h.project('\n'.join(lines) + '\n', shared=None)
    result, data = h.metadata(path, 2)
    h.validate('symbol-metadata-v2', 'numeric format metadata', result.stdout)
    constants = by_name((data or {}).get('constants'))
    check(result.returncode == 0 and len(constants) == len(integers) + len(floats),
          f'numeric constants missing: {len(constants)} {result.stderr[:200]!r}')
    for name, (kind, value) in integers.items():
        info = constants.get(f'app.{name}', {}).get('constant') or {}
        check(info == {'type': kind, 'value': str(value)}, f'{name}: {info!r} != {kind} {value}')
        if name == 'U64M':
            check(info.get('value') == str(2 ** 64 - 1), 'U64 max lost precision (must not pass through a double)')
    for name, text in floats.items():
        info = constants.get(f'app.{name}', {}).get('constant') or {}
        value = info.get('value')
        if not check(info.get('type') == 'F32' and isinstance(value, str), f'{name}: bad F32 info {info!r}'):
            continue
        # Round trip: the string, parsed as binary32, has the same bits as the literal rounded to binary32.
        same = f32_bits(f32_round(value)) == f32_bits(f32_round(text))
        check(same, f'{name}: {value!r} does not round-trip to the binary32 value of {text}')
        # And it carries enough digits that binary64 parsing cannot hide a different binary32.
        check(float(value) == f32_round(text) or f32_bits(f32_round(value)) == f32_bits(f32_round(text)),
              f'{name}: value string is not a faithful binary32 rendering')
    check(constants['app.F32N']['constant']['value'].startswith('-') and
          f32_bits(f32_round(constants['app.F32N']['constant']['value'])) == struct.pack('<f', -0.0),
          'F32 negative zero lost its sign')
    check(constants['app.F32B']['constant']['value'] == '16777216',
          f'F32 16777217 must round to 16777216: {constants["app.F32B"]["constant"]}')
    # A binary32 value must not show binary64 noise: 0.1f is not rendered as 0.10000000149011612.
    check(len(constants['app.F32A']['constant']['value']) <= len('0.100000001') + 1,
          f'F32 rendered with binary64 digits: {constants["app.F32A"]["constant"]}')


def out_of_range_sources(h):
    """Unrepresentable constants are rejected at check time; no metadata is invented."""
    bad = {
        'U8 256': ('U8', '256'), 'U16 65536': ('U16', '65536'), 'U32 2^32': ('U32', '4294967296'),
        'U64 2^64': ('U64', '18446744073709551616'), 'USize 2^64': ('USize', '18446744073709551616'),
        'U8 negative': ('U8', '-1'), 'I8 128': ('I8', '128'), 'I8 -129': ('I8', '-129'),
        'I16 32768': ('I16', '32768'), 'I32 2^31': ('I32', '2147483648'),
        'I64 2^63': ('I64', '9223372036854775808'),
        'F32 3.5e38': ('F32', '3.5e38'), 'F32 1e-50': ('F32', '1.0e-50'),
        'F64 1e999': ('F64', '1.0e999'), 'F64 inf': ('F64', '1.0 / 0.0'),
        'F32 inf': ('F32', '1.0 / 0.0'), 'F64 nan': ('F64', '0.0 / 0.0'),
        'I32 overflow': ('I32', '2147483647 + 1'),
    }
    for label, (kind, value) in bad.items():
        path = h.project(f'module app;\npub const X: {kind} = {value};\nfn main() -> I32 {{ return 0; }}\n', shared=None)
        for flags in (('--metadata-version', '2'), ()):
            result = h.run('check', path, '--dump-metadata', *flags, '--diagnostics', 'json')
            data = h.json_of(result)
            h.validate('diagnostics-v1', f'{label} diagnostics', result.stdout)
            check(result.returncode == 1 and data and data['status'] == 1 and data['diagnostics']
                  and data['diagnostics'][0]['category'] == 'source' and 'symbol_metadata' not in data,
                  f'{label} {flags}: must fail as a source error without metadata: {result.stdout[:200]!r}')


def v2_envelope(h):
    """`--diagnostics json` nests the metadata object inside the diagnostics envelope."""
    path = h.project()
    for version, schema in ((2, 'symbol-metadata-v2'), (1, 'symbol-metadata-v1'), (None, 'symbol-metadata-v1')):
        argv = ['check', path, '--dump-metadata', '--diagnostics', 'json']
        if version is not None:
            argv += ['--metadata-version', str(version)]
        result = h.run(*argv)
        h.validate('diagnostics-v1', f'nested envelope version {version}', result.stdout)
        data = h.json_of(result)
        nested = (data or {}).get('symbol_metadata')
        check(result.returncode == 0 and data and data['status'] == 0 and data['diagnostics'] == []
              and isinstance(nested, dict) and nested.get('schema_version') == (version or 1),
              f'nested envelope version {version}: {result.stdout[:200]!r}')
        h.validate(schema, f'nested metadata version {version}', json.dumps(nested))
        plain, plain_data = h.metadata(path, version)
        check(nested == plain_data, f'nested metadata differs from the plain dump (version {version})')
    # The nested v2 object and plain v2 dump are the same document in library mode too.
    lib = h.project('module lib;\npub const LIMIT: I32 = 7;\n', shared=None)
    result = h.run('check', lib, '--library', '--dump-metadata', '--metadata-version', '2', '--diagnostics', 'json')
    h.validate('diagnostics-v1', 'library nested envelope', result.stdout)
    nested = (h.json_of(result) or {}).get('symbol_metadata') or {}
    h.validate('symbol-metadata-v2', 'library nested metadata', json.dumps(nested))
    check('lib.LIMIT' in by_name(nested.get('constants')), 'library nested v2 metadata lacks the constant')


def utf8_body(h):
    """--body truncation is byte-bounded, UTF-8 safe, and a prefix of the full initializer."""
    initializer = '5 // ünïcödé ✓ 日本\n    + 2'
    path = h.project(f'module app;\npub const X: I32 = {initializer};\nfn main() -> I32 {{ return 0; }}\n', shared=None)
    result, data = h.inspect('symbol', 'app.X', path, '--body')
    full = ((data or {}).get('result') or {}).get('body')
    check(result.returncode == 0 and full == initializer and data['result'].get('body_truncated') is False,
          f'full body must be exactly the initializer text: {full!r}')
    encoded = initializer.encode()
    for limit in range(1, len(encoded) + 2):
        result, data = h.inspect('symbol', 'app.X', path, '--body', '--max-body-bytes', str(limit))
        body = ((data or {}).get('result') or {}).get('body')
        if not check(result.returncode == 0 and isinstance(body, str), f'limit {limit}: no body {result.stdout[:100]!r}'):
            continue
        expected = encoded[:limit].decode('utf-8', errors='ignore') if limit < len(encoded) else initializer
        ok = (len(body.encode()) <= limit and body == expected
              and data['result'].get('body_truncated') is (limit < len(encoded)))
        check(ok, f'limit {limit}: body {body!r} != expected {expected!r} / truncated flag {data["result"].get("body_truncated")}')
        if limit in (9, 12, 13, 31, 32):
            h.validate('inspection-v2', f'utf8 body limit {limit}', result.stdout)


def schema_mutations(h):
    """Valid v2 documents pass; targeted corruptions must be rejected by the v2 schemas."""
    path = h.project()

    def rejects(schema, label, document):
        h.fresh += 1
        folder = h.tmp / 'schemas'
        folder.mkdir(exist_ok=True)
        target = folder / f'mutant-{h.fresh}.json'
        target.write_text(json.dumps(document))
        if not (SCHEMA_DIR / f'{schema}.json').is_file():
            return check(False, f'{label}: schema {schema}.json is missing')
        done = subprocess.run([sys.executable, str(VALIDATOR), str(SCHEMA_DIR / f'{schema}.json'), str(target)],
                              capture_output=True, text=True, timeout=60)
        return check(done.returncode != 0, f'{label}: corrupted document was accepted by {schema}')

    def clone(value):
        return json.loads(json.dumps(value))

    metadata = h.metadata(path, 2)[1]
    constant_query = h.inspect('symbol', 'app.LIMIT', path)[1]
    function_query = h.inspect('symbol', 'app.use_limit', path)[1]
    for schema, label, document in (('symbol-metadata-v2', 'metadata', metadata),
                                    ('inspection-v2', 'constant inspection', constant_query),
                                    ('inspection-v2', 'function inspection', function_query)):
        h.validate(schema, f'pristine {label}', json.dumps(document))

    def mutate(document, edit):
        copy = clone(document)
        edit(copy)
        return copy

    summary = lambda d: d['result']['summary']
    rejects('inspection-v2', 'wrong summary kind', mutate(constant_query, lambda d: summary(d).update(kind='constant_value')))
    rejects('inspection-v2', 'numeric constant value', mutate(constant_query, lambda d: summary(d)['constant'].update(value=7)))
    rejects('inspection-v2', 'boolean constant value', mutate(constant_query, lambda d: summary(d)['constant'].update(value=True)))
    rejects('inspection-v2', 'numeric constant type', mutate(constant_query, lambda d: summary(d)['constant'].update(type=32)))
    rejects('inspection-v2', 'constant info missing type', mutate(constant_query, lambda d: summary(d)['constant'].pop('type')))
    rejects('inspection-v2', 'constant info extra field', mutate(constant_query, lambda d: summary(d)['constant'].update(extra=1)))
    rejects('inspection-v2', 'function with non-null constant',
            mutate(function_query, lambda d: summary(d).update(constant={'type': 'I32', 'value': '1'})))
    rejects('inspection-v2', 'function without constant slot', mutate(function_query, lambda d: summary(d).pop('constant')))
    rejects('inspection-v2', 'constant without constant slot', mutate(constant_query, lambda d: summary(d).pop('constant')))
    rejects('inspection-v2', 'schema_version 1', mutate(constant_query, lambda d: d.update(schema_version=1)))
    first = lambda d: d['constants'][0]
    rejects('symbol-metadata-v2', 'metadata schema_version 1', mutate(metadata, lambda d: d.update(schema_version=1)))
    rejects('symbol-metadata-v2', 'metadata missing constants', mutate(metadata, lambda d: d.pop('constants')))
    rejects('symbol-metadata-v2', 'metadata numeric constant value', mutate(metadata, lambda d: first(d)['constant'].update(value=7)))
    rejects('symbol-metadata-v2', 'metadata null constant info', mutate(metadata, lambda d: first(d).update(constant=None)))
    rejects('symbol-metadata-v2', 'metadata wrong kind', mutate(metadata, lambda d: first(d).update(kind='function')))
    rejects('symbol-metadata-v2', 'metadata bad hash', mutate(metadata, lambda d: first(d).update(body_hash='xyz')))
    rejects('symbol-metadata-v2', 'metadata bad proof status', mutate(metadata, lambda d: first(d)['status'].update(proof=True)))
    # The v1 schemas stay strict about the v2 additions: a v2 document is not a valid v1 document.
    h.fresh += 1
    stray = h.tmp / 'schemas' / f'v1-with-v2-{h.fresh}.json'
    stray.write_text(json.dumps(metadata))
    done = subprocess.run([sys.executable, str(VALIDATOR), str(SCHEMA_DIR / 'symbol-metadata-v1.json'), str(stray)],
                          capture_output=True, text=True, timeout=60)
    check(done.returncode != 0, 'a v2 metadata document was accepted by the v1 schema')


def v2_inspect(h):
    path = h.project()
    for name, (kind, value) in {'app.LIMIT': ('I32', '7'), 'app.BASE': ('I32', '3'),
                                'app.WIDE': ('I64', '9000000000'), 'app.FLAG': ('Bool', 'true'),
                                'app.shared.CAP': ('I32', '40')}.items():
        result, data = h.inspect('symbol', name, path)
        h.validate('inspection-v2', f'inspect {name}', result.stdout)
        summary = ((data or {}).get('result') or {}).get('summary', {})
        check(result.returncode == 0 and data and data['status'] == 'ok' and data['schema_version'] == 2
              and summary.get('kind') == 'constant' and summary.get('qualified_name') == name,
              f'inspect symbol {name} v2 wrong: {result.stdout[:300]!r} {result.stderr[:200]!r}')
        check(summary.get('constant') == {'type': kind, 'value': value}, f'{name}: summary.constant {summary.get("constant")!r}')
        check(HEX16.match(str(summary.get('symbol_id'))) and summary.get('source_span', {}).get('line'),
              f'{name}: summary lacks symbol_id/source span')
        check(summary.get('status', {}).get('proof') == 'not_requested' and summary.get('status', {}).get('test') == 'not_run',
              f'{name}: status slots wrong {summary.get("status")}')
        check((data or {}).get('result', {}).get('body') is None, f'{name}: body returned without --body')
    # Consistency with the metadata dump.
    meta = by_name(h.metadata(path, 2)[1].get('constants'))
    result, data = h.inspect('symbol', 'app.LIMIT', path)
    summary = data['result']['summary']
    check(all(summary.get(f) == meta['app.LIMIT'].get(f) for f in ('symbol_id', 'document_hash', 'interface_hash', 'body_hash')),
          'inspect summary and --dump-metadata disagree about app.LIMIT')
    # Non-constants carry constant: null in v2.
    for kind, name in (('symbol', 'app.use_limit'), ('symbol', 'app.Pair')):
        result, data = h.inspect(kind, name, path)
        h.validate('inspection-v2', f'v2 inspect {name}', result.stdout)
        summary = ((data or {}).get('result') or {}).get('summary', {})
        check(result.returncode == 0 and 'constant' in summary and summary['constant'] is None
              and summary.get('kind') in ('function', 'record'),
              f'{name}: v2 nonconstant summary must carry constant: null: {result.stdout[:300]!r}')
    # Body: initializer expression only, bounded.
    result, data = h.inspect('symbol', 'app.LIMIT', path, '--body')
    check(result.returncode == 0 and (data or {}).get('result', {}).get('body') == 'BASE * 2 + 1',
          f'--body must return only the initializer expression: {result.stdout[:300]!r}')
    h.validate('inspection-v2', 'inspect --body', result.stdout)
    result, data = h.inspect('symbol', 'app.LIMIT', path, '--body', '--max-body-bytes', '4')
    body = (data or {}).get('result', {}).get('body', '')
    check(result.returncode == 0 and body is not None and len(body.encode()) <= 4
          and data['result'].get('body_truncated') is True and 'BASE * 2 + 1'.startswith(body),
          f'--max-body-bytes must bound the initializer: {result.stdout[:300]!r}')
    # Rejected queries: not a function / no layout; errors, no crash, valid schema.
    for kind in ('callers', 'cost', 'layout'):
        result, data = h.inspect(kind, 'app.LIMIT', path)
        h.validate('inspection-v2', f'v2 {kind} on constant', result.stdout)
        check(result.returncode != 0 and data and data.get('status') == 'error' and data.get('result') is None
              and data['error']['code'].startswith('L001-'),
              f'{kind} on a constant must be rejected: {result.returncode} {result.stdout[:200]!r}')
    # Unknown names stay query errors in v2.
    result, data = h.inspect('symbol', 'app.NOPE', path)
    check(result.returncode != 0 and data and data['status'] == 'error' and data['error']['code'] == 'L001-QUERY-001',
          f'unknown v2 symbol: {result.stdout[:200]!r}')
    # Callers of a function that uses a constant still work in v2.
    result, data = h.inspect('callers', 'app.use_limit', path)
    check(result.returncode == 0 and data and data['status'] == 'ok', 'v2 callers of a function broke')
    # A private constant is reachable by name inside the project (inspection is not a visibility check).
    result, data = h.inspect('symbol', 'app.BASE', path)
    check(result.returncode == 0 and data['result']['summary']['public'] is False, 'private constant public flag wrong')


def packages(h):
    world = h.package_world()
    result, data = h.metadata(world, 2)
    h.validate('symbol-metadata-v2', 'package v2 metadata', result.stdout)
    constants = by_name((data or {}).get('constants'))
    check({'shape.cfg.SIDE', 'shape.cfg.AREA'} <= set(constants),
          f'local package constants missing from v2 metadata: {sorted(constants)} {result.stderr[:200]!r}')
    check(constants.get('shape.cfg.AREA', {}).get('constant') == {'type': 'I32', 'value': '16'},
          f'dependency constant folded value wrong: {constants.get("shape.cfg.AREA")}')
    check(Path(constants.get('shape.cfg.AREA', {}).get('source_file', '')).as_posix().endswith('deps/base/src/shape/cfg.l001'),
          'dependency constant source file lost its package origin')
    result, data = h.inspect('symbol', 'shape.cfg.AREA', world)
    h.validate('inspection-v2', 'package constant inspect', result.stdout)
    summary = ((data or {}).get('result') or {}).get('summary', {})
    check(result.returncode == 0 and summary.get('kind') == 'constant'
          and summary.get('constant') == {'type': 'I32', 'value': '16'},
          f'package constant inspection wrong: {result.stdout[:300]!r}')
    result, data = h.inspect('symbol', 'shape.cfg.AREA', world, '--body')
    check((data or {}).get('result', {}).get('body') == 'SIDE * SIDE', f'package constant body: {result.stdout[:300]!r}')
    # Dependency constant change flows through the v2 interface hash of its module and rechecks users.
    before = {x['module']: x['interface_hash'] for x in h.metadata(world, 2)[1]['module_interfaces']}
    cfg = world / 'deps/base/src/shape/cfg.l001'
    cfg.write_text(BASE_LIB.replace('SIDE: I32 = 4', 'SIDE: I32 = 5'))
    _, after_data = h.metadata(world, 2)
    after = {x['module']: x['interface_hash'] for x in after_data['module_interfaces']}
    check(after.get('shape.cfg') != before.get('shape.cfg'), 'dependency constant change did not change its v2 interface hash')
    check(by_name(after_data['constants'])['shape.cfg.AREA']['constant']['value'] == '25', 'dependent folded value stale')
    check(h.run('check', world).returncode == 0, 'compatible dependency constant change broke the package world')
    cfg.write_text(BASE_LIB.replace('AREA: I32', 'AREA: I64').replace('SIDE * SIDE', '16'))
    check(h.run('check', world).returncode == 1,
          'dependency constant type change that breaks the root importer was not rechecked')
    # Same constant seen from both direct dependency and the root through the shared module name.
    shared = h.project()
    names = [c['qualified_name'] for c in (h.metadata(shared, 2)[1] or {}).get('constants', [])]
    check(names.count('app.shared.CAP') == 1, f'shared qualified constant duplicated: {names}')


def direct_file(h):
    """Standalone library source outside any src tree."""
    directory = h.tmp / 'direct'
    write(directory, 'lib.l001', 'module lib;\npub const LIMIT: I32 = 7;\npub const DOUBLE: I32 = LIMIT * 2;\n')
    path = directory / 'lib.l001'
    default = h.run('check', path, '--dump-metadata')
    check(default.returncode != 0, 'direct library without --library must still need main')
    result, data = h.metadata(path, 2, '--library')
    h.validate('symbol-metadata-v2', 'direct file v2 metadata', result.stdout)
    constants = by_name((data or {}).get('constants'))
    check(result.returncode == 0 and constants.get('lib.DOUBLE', {}).get('constant') == {'type': 'I32', 'value': '14'}
          and constants.get('lib.LIMIT', {}).get('public') is True,
          f'direct file constants wrong: {result.stdout[:300]!r} {result.stderr[:200]!r}')
    result, data = h.inspect('symbol', 'lib.DOUBLE', path, '--library')
    h.validate('inspection-v2', 'direct file constant inspect', result.stdout)
    check(result.returncode == 0 and data and data['result']['summary']['kind'] == 'constant',
          f'direct file constant inspect failed: {result.stdout[:200]!r} {result.stderr[:200]!r}')
    result, data = h.inspect('symbol', 'lib.DOUBLE', path, '--library', '--body')
    check((data or {}).get('result', {}).get('body') == 'LIMIT * 2', f'direct body: {result.stdout[:200]!r}')
    # Direct-file edit: absolute document path, no PROJECT argument.
    item = constants.get('lib.LIMIT', {})
    original = path.read_text()
    request = {'schema_version': 1, 'document': str(path), 'expected_hash': item.get('document_hash', '0' * 16),
               'symbol': 'lib.LIMIT', 'replacement': 'pub const LIMIT: I32 = 8;'}
    for name, body in (('preview', request), ('apply', dict(request, apply=True)),
                       ('bad', dict(request, apply=True, replacement='pub const LIMIT: Bool = true;'))):
        (h.tmp / f'c-direct-{name}.json').write_text(json.dumps(body))

    def run(name):
        done = h.run('edit', h.tmp / f'c-direct-{name}.json', '--library', '--json')
        h.validate('edit-response-v1', f'direct constant edit {name}', done.stdout)
        return done.returncode, h.json_of(done)

    status, report = run('preview')
    check(status == 0 and report and report['status'] == 'preview' and path.read_text() == original,
          f'direct constant preview: {status} {report}')
    status, report = run('bad')
    check(status != 0 and report and report['applied'] is False and path.read_text() == original,
          f'direct constant type-change apply must reject atomically (DOUBLE = LIMIT * 2 no longer typechecks): {status} {report}')
    status, report = run('apply')
    check(status == 0 and report and report['status'] == 'applied' and 'LIMIT: I32 = 8' in path.read_text()
          and path.read_text().replace('= 8;', '= 7;') == original,
          f'direct constant apply: {status} {report}')
    after = by_name(h.metadata(path, 2, '--library')[1].get('constants'))
    check(after['lib.DOUBLE']['constant']['value'] == '16' and after['lib.LIMIT']['symbol_id'] == item['symbol_id'],
          'direct constant edit did not update dependents or kept a different identity')


class EditRun:
    def __init__(self, h, path, symbol, document='src/main.l001', library=False):
        self.h, self.path, self.symbol, self.document, self.library = h, Path(path), symbol, document, library
        self.count = 0

    def target(self):
        return self.path / self.document

    def hash(self):
        data = self.h.metadata(self.path, 2, *(['--library'] if self.library else []))[1]
        item = by_name((data or {}).get('constants')).get(self.symbol)
        return item['document_hash'] if item else '0' * 16

    def run(self, replacement, apply=False, expected=None):
        self.count += 1
        request = {'schema_version': 1, 'document': self.document,
                   'expected_hash': expected or self.hash(), 'symbol': self.symbol, 'replacement': replacement}
        if apply:
            request['apply'] = True
        name = self.h.tmp / f'c-edit-{self.h.next("req").name}.json'
        name.write_text(json.dumps(request))
        self.h.validate('edit-request-v1', f'constant edit request {self.count}', json.dumps(request))
        extra = ['--library'] if self.library else []
        done = self.h.run('edit', name, self.path, *extra, '--json')
        self.h.validate('edit-response-v1', f'constant edit {self.count}', done.stdout)
        return done.returncode, self.h.json_of(done)


def tree_bytes(root):
    return {p.relative_to(root).as_posix(): p.read_bytes() for p in sorted(Path(root).rglob('*')) if p.is_file()}


def edits(h):
    for library in (False, True):
        mode = 'library' if library else 'application'
        entry = ENTRY if not library else ENTRY.replace('fn main() -> I32 { return use_limit() - 7; }\n', '')
        path = h.project(entry)
        edit = EditRun(h, path, 'app.LIMIT', library=library)
        meta_before = by_name(h.metadata(path, 2, *(['--library'] if library else []))[1].get('constants'))
        identity = meta_before['app.LIMIT']['symbol_id']
        original = tree_bytes(path)
        good = 'pub const LIMIT: I32 = BASE * 2 + 2;'

        status, report = edit.run(good)
        check(status == 0 and report and report['status'] == 'preview' and report['applied'] is False
              and 'app' in report['rechecked_modules'] and tree_bytes(path) == original
              and 'BASE * 2 + 2' in json.dumps(report.get('diff')),
              f'{mode}: constant preview wrong or wrote files: {status} {report}')
        # Rejections are atomic: report is an error, applied False, every byte unchanged.
        rejects = {
            'stale': dict(replacement=good, apply=True, expected='0' * 16),
            'type change breaks caller': dict(replacement='pub const LIMIT: Bool = true;', apply=True),
            'type change to wide breaks caller': dict(replacement='pub const LIMIT: I64 = 7;', apply=True),
            'out of range': dict(replacement='pub const LIMIT: I32 = 2147483648;', apply=True),
            'overflow trap': dict(replacement='pub const LIMIT: I32 = 2147483647 + 1;', apply=True),
            'divide trap': dict(replacement='pub const LIMIT: I32 = 1 / 0;', apply=True),
            'wrong kind': dict(replacement='pub fn LIMIT() -> I32 { return 7; }', apply=True),
            'wrong name': dict(replacement='pub const OTHER: I32 = 7;', apply=True),
            'syntax': dict(replacement='pub const LIMIT: I32 = ;', apply=True),
            'undefined name': dict(replacement='pub const LIMIT: I32 = MISSING;', apply=True),
            'non-scalar': dict(replacement='pub const LIMIT: Text = "x";', apply=True),
        }
        for label, kwargs in rejects.items():
            status, report = edit.run(**kwargs)
            check(status != 0 and report and report['status'] == 'error' and report['applied'] is False
                  and report['error']['code'].startswith('L001-EDIT-') and tree_bytes(path) == original,
                  f'{mode}: {label} was not rejected atomically: {status} {report}')
        # Preview of a type-changing edit never applies either.
        status, report = edit.run('pub const LIMIT: Bool = true;')
        check(status != 0 and report and report['applied'] is False and tree_bytes(path) == original,
              f'{mode}: type-changing preview wrote or accepted: {status} {report}')
        # A real apply rewrites only the declaration and preserves identity.
        status, report = edit.run(good, apply=True)
        after_text = (path / 'src/main.l001').read_text()
        check(status == 0 and report and report['status'] == 'applied' and report['applied'] is True
              and after_text == entry.replace('BASE * 2 + 1', 'BASE * 2 + 2'),
              f'{mode}: constant apply wrong: {status} {report}')
        check(tree_bytes(path).keys() == original.keys()
              and all(tree_bytes(path)[k] == v for k, v in original.items() if k != 'src/main.l001'),
              f'{mode}: constant edit modified another file')
        later = by_name(h.metadata(path, 2, *(['--library'] if library else []))[1].get('constants'))
        check(later['app.LIMIT']['symbol_id'] == identity and later['app.LIMIT']['constant']['value'] == '8'
              and later['app.LIMIT']['body_hash'] != meta_before['app.LIMIT']['body_hash'],
              f'{mode}: constant body edit lost identity or did not update value/hash')
        check('app' in report['rechecked_modules'], f'{mode}: caller module of the constant was not rechecked: {report}')
        status, report = edit.run(good, apply=True, expected=meta_before['app.LIMIT']['document_hash'])
        check(status != 0 and report and report['applied'] is False, f'{mode}: stale hash after apply accepted')
        check(h.run('check', path, *(['--library'] if library else [])).returncode == 0, f'{mode}: tree invalid after apply')

    # Cross-module: shared module constant used by the entry module.
    path = h.project()
    edit = EditRun(h, path, 'app.shared.CAP', document='src/app/shared.l001')
    original = tree_bytes(path)
    status, report = edit.run('pub const CAP: I32 = 41;')
    check(status == 0 and report and report['status'] == 'preview' and {'app', 'app.shared'} <= set(report['rechecked_modules'])
          and tree_bytes(path) == original, f'shared constant preview must recheck importers: {status} {report}')
    status, report = edit.run('pub const CAP: Bool = true;', apply=True)
    check(status != 0 and report and report['applied'] is False and tree_bytes(path) == original,
          f'shared constant type change must be rejected by importer: {status} {report}')
    status, report = edit.run('const CAP: I32 = 40;', apply=True)
    check(status != 0 and report and report['applied'] is False and tree_bytes(path) == original,
          f'making an imported constant private must be rejected by its importer: {status} {report}')
    status, report = edit.run('pub const CAP: I32 = 41;', apply=True)
    check(status == 0 and report['applied'] is True and 'CAP: I32 = 41' in (path / 'src/app/shared.l001').read_text(),
          f'shared constant apply: {status} {report}')
    # Function and type edits keep working next to constants (edit-v1 unchanged).
    function = h.project()
    meta = by_name(h.metadata(function)[1]['functions'])
    request = {'schema_version': 1, 'document': 'src/main.l001', 'expected_hash': meta['app.use_limit']['document_hash'],
               'symbol': 'app.use_limit', 'replacement': 'pub fn use_limit() -> I32 { return LIMIT + 0; }'}
    (h.tmp / 'c-fn.json').write_text(json.dumps(request))
    done = h.run('edit', h.tmp / 'c-fn.json', function, '--json')
    h.validate('edit-response-v1', 'function edit next to constants', done.stdout)
    report = h.json_of(done)
    check(done.returncode == 0 and report and report['status'] == 'preview', f'function edit regressed: {done.stdout[:200]!r}')
    # Local package constant edit: dependency constant referenced from the root.
    world = h.package_world()
    edit = EditRun(h, world, 'shape.cfg.SIDE', document='deps/base/src/shape/cfg.l001')
    original = tree_bytes(world)
    status, report = edit.run('pub const SIDE: I32 = 5;')
    check(status == 0 and report and report['status'] == 'preview' and tree_bytes(world) == original,
          f'package dependency constant preview: {status} {report}')
    status, report = edit.run('pub const SIDE: Bool = true;', apply=True)
    check(status != 0 and report and report['applied'] is False and tree_bytes(world) == original,
          f'package dependency constant type change must be rejected atomically: {status} {report}')


def main():
    if not __debug__:
        raise SystemExit('constant tool checks require checks to run; Python -O is not permitted')
    parser = argparse.ArgumentParser()
    parser.add_argument('--compiler', type=Path, required=True)
    args = parser.parse_args()
    if not (args.compiler.is_file() and os.access(args.compiler, os.X_OK)):
        raise SystemExit(f'supplied compiler is not an executable file: {args.compiler}')
    with tempfile.TemporaryDirectory(prefix='l001-constants-') as folder:
        harness = Harness(args.compiler.resolve(), folder)
        for scenario in (cli_options, v1_preserved, v2_metadata, value_formats, numeric_formats, out_of_range_sources,
                         v2_envelope, utf8_body, schema_mutations, v2_inspect, packages, direct_file, edits):
            try:
                scenario(harness)
            except Exception:
                check(False, f'{scenario.__name__} raised:\n{traceback.format_exc()}')
    if FAILURES or CASES == 0:
        for message in FAILURES:
            print('FAIL:', message, file=sys.stderr)
        print(f'{len(FAILURES)} of {CASES} constant tool checks failed', file=sys.stderr)
        raise SystemExit(1)
    print('Constant metadata v2, inspection v2, edits and option handling passed')
    print(f'L001_CASES={CASES}')


if __name__ == '__main__':
    main()
