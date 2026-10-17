#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Counted real-program checks; no security or platform-parity claim."""
import argparse
import errno
import json
import os
from pathlib import Path
import random
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def fingerprint(payload):
    value = 0xcbf29ce484222325
    for octet in payload:
        value = ((value ^ octet) * 0x100000001b3) % (1 << 64)
    return value


def main():
    if not __debug__:
        raise SystemExit('asset audit checks require assertions; Python -O is not permitted')
    parser = argparse.ArgumentParser()
    parser.add_argument('--compiler', type=Path, required=True)
    parser.add_argument('--cc', required=True)
    args = parser.parse_args()
    assert fingerprint(b'') == 0xcbf29ce484222325
    assert fingerprint(b'a') == 0xaf63dc4c8601ec8c
    assert fingerprint(b'foobar') == 0x85944171f73967e8
    cases = 3
    with tempfile.TemporaryDirectory(prefix='l001-asset-audit-') as folder:
        tmp = Path(folder)
        sentinel = tmp / 'not-an-executable'
        sentinel.write_bytes(b'preserve supplied compiler bytes\n')
        sentinel.chmod(0o600)
        rejected = subprocess.run(['bash', str(ROOT / 'tests/asset_audit.sh')],
                                  env={**os.environ, 'L001_TEST_COMPILER': str(sentinel)},
                                  capture_output=True, timeout=15)
        assert rejected.returncode != 0 and b'L001_CASES=' not in rejected.stdout
        assert b'supplied test compiler' in rejected.stderr
        assert sentinel.read_bytes() == b'preserve supplied compiler bytes\n'
        cases += 1
        project = tmp / 'project'
        shutil.copytree(ROOT / 'examples/asset_audit', project)
        payloads = [b'', b'a', b'foobar', bytes(range(256)), b'\xff\0\xfe\x80',
                    '\u03bb\0\u00e9'.encode(), bytes(range(256)) * 1024]
        rng = random.Random(20261016)
        payloads += [bytes(rng.randrange(256) for _ in range(length)) for length in (1, 7, 257, 1023)]
        paths = []
        for index, payload in enumerate(payloads):
            path = tmp / (f'input-{index}-\u03bb space\tline\n.bin')
            path.write_bytes(payload)
            paths.append(path)
        missing = tmp / 'missing.bin'
        directory = tmp / 'directory'
        directory.mkdir()
        dash_path = tmp / '-dash.bin'
        dash_path.write_bytes(b'no flags')
        for profile in ('debug', 'release'):
            binary = tmp / ('asset-audit-' + profile)
            command = [str(args.compiler.resolve()), 'build', str(project), '--cc', args.cc, '-o', str(binary)]
            if profile == 'release':
                command.append('--release')
            built = subprocess.run(command, capture_output=True, text=True, timeout=90)
            assert built.returncode == 0, built.stdout + built.stderr
            metadata = json.loads(Path(str(binary) + '.build.json').read_text())
            assert len(metadata['source_hashes']) == 3
            cases += 1

            def run(inputs, expected_status, **options):
                nonlocal cases
                result = subprocess.run([str(binary), *map(os.fspath, inputs)],
                                        capture_output=True, timeout=15, **options)
                assert result.returncode == expected_status, result
                cases += 1
                return result

            empty = run([], 2)
            assert empty.stdout == b'' and empty.stderr == b'usage: asset_audit FILE...\n'
            for index, path in enumerate(paths):
                result = run([path], 0)
                expected = ('L001-ASSET-REPORT\t1\n0\tok\t' + str(len(payloads[index])) + '\t'
                            + str(fingerprint(payloads[index])) + '\nend\t1\t0\n').encode()
                assert result.stdout == expected and result.stderr == b'', result
                assert path.read_bytes() == payloads[index]
            repeated = run([paths[2], paths[0], paths[2]], 0)
            rows = repeated.stdout.decode().splitlines()
            assert rows == ['L001-ASSET-REPORT\t1', f'0\tok\t6\t{fingerprint(b"foobar")}',
                            f'1\tok\t0\t{fingerprint(b"")}', f'2\tok\t6\t{fingerprint(b"foobar")}', 'end\t3\t0']
            assert not repeated.stderr
            mixed = run([missing, paths[3], missing, paths[0]], 1)
            assert mixed.stdout.decode().splitlines() == ['L001-ASSET-REPORT\t1',
                f'0\terror\t0\t{errno.ENOENT}', f'1\tok\t256\t{fingerprint(bytes(range(256)))}',
                f'2\terror\t0\t{errno.ENOENT}', f'3\tok\t0\t{fingerprint(b"")}', 'end\t4\t2']
            assert not mixed.stderr
            failed = run([directory], 1)
            failed_rows = failed.stdout.decode().splitlines()
            assert failed_rows[0] == 'L001-ASSET-REPORT\t1' and failed_rows[-1] == 'end\t1\t1'
            fields = failed_rows[1].split('\t')
            assert fields[:3] == ['0', 'error', '0'] and int(fields[3]) > 0 and not failed.stderr
            all_files = run(paths, 0)
            assert len(all_files.stdout.decode().splitlines()) == len(paths) + 2
            assert all_files.stdout.endswith(f'end\t{len(paths)}\t0\n'.encode()) and not all_files.stderr
            assert all(path.read_bytes() == payload for path, payload in zip(paths, payloads))
            relative = run(['-dash.bin'], 0, cwd=tmp)
            assert relative.stdout == (f'L001-ASSET-REPORT\t1\n0\tok\t8\t{fingerprint(b"no flags")}\n'
                                       'end\t1\t0\n').encode() and not relative.stderr
            empty_path = run([''], 1)
            fields = empty_path.stdout.decode().splitlines()
            assert fields == ['L001-ASSET-REPORT\t1', f'0\terror\t0\t{errno.ENOENT}', 'end\t1\t1']
            assert not empty_path.stderr
            if os.name == 'posix':
                invalid_arg = run([b'non-utf8-\xff.bin'], 101)
                assert invalid_arg.stdout == b'L001-ASSET-REPORT\t1\n'
                assert b'L001 runtime trap' in invalid_arg.stderr
                closed_output = subprocess.run([str(binary), str(paths[0])], stderr=subprocess.PIPE,
                                               preexec_fn=lambda: os.close(1), timeout=15)
                assert closed_output.returncode == 102 and b'console write failure' in closed_output.stderr
                cases += 1
            if Path('/dev/null').exists():
                null_input = run(['/dev/null'], 0)
                assert null_input.stdout == (f'L001-ASSET-REPORT\t1\n0\tok\t0\t{fingerprint(b"")}\n'
                                             'end\t1\t0\n').encode() and not null_input.stderr
            if Path('/dev/full').exists():
                with open('/dev/full', 'wb', buffering=0) as full:
                    full_output = subprocess.run([str(binary), str(paths[0])], stdout=full,
                                                 stderr=subprocess.PIPE, timeout=15)
                assert full_output.returncode == 102 and b'console write failure' in full_output.stderr
                cases += 1
    assert cases > 0
    print('Asset audit: independent vectors, bytes, paths, failures and debug/release passed')
    print(f'L001_CASES={cases}')


if __name__ == '__main__':
    main()
