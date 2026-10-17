#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Checked constant/runtime agreement at signed minima; independent Python ints."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--compiler', type=Path, required=True)
    args = parser.parse_args()
    compiler = args.compiler.resolve()
    if not compiler.is_file() or not os.access(compiler, os.X_OK):
        raise SystemExit('required compiler missing')
    cc = os.environ.get('L001_TEST_CC', 'gcc')
    count, failures = 0, []

    def check(condition, label):
        nonlocal count
        count += 1
        if not condition:
            failures.append(label)

    def run(*arguments):
        return subprocess.run([str(compiler), *map(str, arguments)], capture_output=True,
                              text=True, timeout=90)

    with tempfile.TemporaryDirectory(prefix='l001-numeric-consistency-') as folder:
        root = Path(folder)
        for width in (8, 16, 32, 64):
            name = f'I{width}'
            magnitude = 1 << (width - 1)
            minimum = -magnitude
            path = root / f'constants-{width}.l001'
            for operator in ('/', '%'):
                source = (f'module numeric;\nconst BAD: {name} = ({minimum}) {operator} -(1);\n'
                          'fn main() -> I32 { return 0; }\n')
                path.write_text(source)
                for version in (1, 2):
                    result = run('check', path, '--dump-metadata', '--metadata-version', version,
                                 '--diagnostics', 'json')
                    data = json.loads(result.stdout)
                    errors = data.get('diagnostics', [])
                    check(result.returncode == 1 and data.get('status') == 1 and errors and
                          errors[0].get('category') == 'source' and
                          errors[0].get('code') == 'L001-CHECK-001' and
                          'trapping constant expression' in errors[0].get('message', '') and
                          'symbol_metadata' not in data,
                          f'{name} min {operator} -1 v{version}: {result.stdout} {result.stderr}')
                    span = errors[0].get('span') if errors else None
                    position = source.index(operator)
                    check(span and 0 <= span['start'] <= position < span['end'] <= len(source.encode()),
                          f'{name} min {operator} -1: missing expression span')
                # The neighboring value is legal: do not reject all negative division.
                source = (f'module numeric;\nconst GOOD: {name} = ({minimum + 1}) {operator} -1;\n'
                          'fn main() -> I32 { return 0; }\n')
                path.write_text(source)
                result = run('check', path, '--dump-metadata', '--metadata-version', 2)
                data = json.loads(result.stdout) if result.returncode == 0 else {}
                expected = magnitude - 1 if operator == '/' else 0
                item = next((x for x in data.get('constants', []) if x['qualified_name'] == 'numeric.GOOD'), {})
                check(result.returncode == 0 and item.get('constant') == {'type': name, 'value': str(expected)},
                      f'{name} neighboring {operator}: {result.stdout} {result.stderr}')

            # Parentheses must not manufacture an unavailable positive signed minimum.
            groups = (f'-({magnitude})', f'-((0x{magnitude:x}))',
                      f'-((({magnitude:_})))', f'((-{magnitude}))', '-(1)')
            functions = ''.join(f'fn low_{i}() -> {name} {{ return {expr}; }}\n'
                                for i, expr in enumerate(groups))
            conditions = ''.join(f'if low_{i}() != {minimum if i < 4 else -1} {{ return {i + 1}; }}\n'
                                 for i in range(len(groups)))
            positive = root / f'groups-{width}.l001'
            positive.write_text('module numeric;\n' + functions + 'fn main() -> I32 {\n' +
                                conditions + 'return 0;\n}\n')
            trap = root / f'trap-{width}.l001'
            trap.write_text(f'module numeric;\nfn neg(value: {name}) -> {name} {{ return -(value); }}\n'
                            f'fn main() -> I32 {{ let value: {name} = {minimum}; '
                            f'let observed: {name} = neg(value); return 0; }}\n')
            for release in (False, True):
                profile = 'release' if release else 'debug'
                for source, expected in ((positive, 0), (trap, 101)):
                    binary = root / f'{source.stem}-{profile}'
                    arguments = ['build', source, '--cc', cc, '-o', binary]
                    if release:
                        arguments.append('--release')
                    result = run(*arguments)
                    check(result.returncode == 0 and binary.is_file(),
                          f'{name} {source.stem} {profile}: build {result.returncode} {result.stderr}')
                    if result.returncode != 0 or not binary.is_file():
                        continue
                    executed = subprocess.run([str(binary)], capture_output=True, timeout=10)
                    check(executed.returncode == expected and
                          (b'L001 runtime trap' in executed.stderr if expected else not executed.stderr),
                          f'{name} {source.stem} {profile}: run {executed.returncode} {executed.stderr!r}')
    if failures:
        raise SystemExit('\n'.join(failures))
    if count == 0:
        raise SystemExit('numeric consistency ran zero checks')
    print(f'L001_CASES={count}')


if __name__ == '__main__':
    main()
