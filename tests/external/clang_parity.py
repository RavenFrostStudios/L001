#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Full registered suite parity with native-call audits and raw output comparisons."""

import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tarfile

from evidence import sha256_file
import doc_support
import source_privacy
from sanitizer_matrix import CASES, validate_inventory


ROOT = Path(__file__).resolve().parents[2]
TIMEOUT = 2400
LOG_LIMIT = 32 * 1024 * 1024
COMMAND_LOG = None


class ParityError(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise ParityError(message)


def registry(root):
    command = ['bash', '-c', 'source "$1/tests/all.sh"; printf "%s\\n" "${required_suites[@]}"',
               'registry', str(root)]
    result = subprocess.run(command, capture_output=True, text=True, timeout=10)
    require(result.returncode == 0, "cannot read required suite registry")
    suites = result.stdout.splitlines()
    require(suites and len(suites) == len(set(suites)), "empty or duplicate suite registry")
    for suite in suites:
        require(re.fullmatch(r"tests/[a-z0-9_]+\.sh", suite) and (root / suite).is_file(),
                f"required suite missing: {suite}")
    return suites


def parse_suite_log(text, suites):
    reports = re.findall(r"(?m)^suite passed: (tests/[a-z0-9_]+\.sh) \(([1-9][0-9]*) cases\)$", text)
    require([name for name, _ in reports] == suites, "missing, duplicate, or reordered suite")
    counts = {name: int(count) for name, count in reports}
    totals = re.findall(r"(?m)^L001_TOTAL_CASES=([1-9][0-9]*)$", text)
    require(len(totals) == 1 and int(totals[0]) == sum(counts.values()),
            "missing or inconsistent aggregate case count")
    return counts


def native_suites(root, suites):
    inventory = json.loads((root / 'tests/external/native-suite-inventory-v1.json').read_text())
    require(set(inventory) == {'version', 'selectedBackend', 'fixedGccProtocol', 'nonNative'}
            and inventory['version'] == 1, "invalid native-suite inventory")
    groups = [inventory[name] for name in ('selectedBackend', 'fixedGccProtocol', 'nonNative')]
    require(all(isinstance(group, list) and all(isinstance(name, str) for name in group)
                for group in groups), "invalid native-suite classification")
    classified = [name for group in groups for name in group]
    require(len(classified) == len(set(classified)) and set(classified) == set(suites),
            "native-suite inventory must classify every registered suite exactly once")
    return [suite for suite in suites if suite in inventory['selectedBackend']]


def read_trace(path):
    require(path.is_file() and path.stat().st_size <= LOG_LIMIT, "native trace missing or oversized")
    records = [json.loads(line) for line in path.read_text().splitlines()]
    require(records, "native trace has zero calls")
    return records


def validate_traces(gcc, clang, required):
    compiles = {}
    for family, records in (("gcc", gcc), ("clang", clang)):
        by_suite = {}
        for record in records:
            require(record.get("backend") == family and isinstance(record.get("argv"), list) and
                    record["argv"] and all(isinstance(arg, str) and arg for arg in record["argv"]),
                    "wrong native backend or malformed trace")
            require(record.get("kind") in ("compile", "probe") and
                    type(record.get("exitStatus")) is int,
                    "unknown native trace kind or invalid exit status")
            hashes = record.get("sourceHashes")
            require(isinstance(hashes, list) and all(isinstance(value, str) and
                    re.fullmatch(r"[0-9a-f]{64}", value) for value in hashes),
                    "native trace source hashes must be SHA-256 values")
            if record.get("kind") != "compile":
                continue
            require(hashes,
                    "native compile lacks status or source hashes")
            if family == "clang":
                require("-fuse-ld=lld" in record["argv"], "Clang compile did not select LLD")
            by_suite.setdefault(record.get("suite"), []).append(record)
        require(set(by_suite) == set(required), "applicable native suite omitted or unexpected")
        for suite, records in by_suite.items():
            require(any(item["exitStatus"] == 0 for item in records),
                    f"zero successful native compiles: {suite}")
        compiles[family] = by_suite
    for suite in required:
        left, right = compiles["gcc"][suite], compiles["clang"][suite]
        require(len(left) == len(right), f"native compile count disagreement: {suite}")
        for a, b in zip(left, right):
            require(a["exitStatus"] == b["exitStatus"] and a["sourceHashes"] == b["sourceHashes"],
                    f"native status/source disagreement: {suite}")
    return {suite: len(compiles["clang"][suite]) for suite in required}


def native_main():
    family = os.environ["L001_PARITY_BACKEND"]
    tool = os.environ["L001_PARITY_REAL_CC"]
    args = sys.argv[1:]
    compile_call = "--version" not in args and any(arg.endswith('.c') for arg in args)
    if family == "clang" and compile_call and "-fuse-ld=lld" not in args:
        args = ["-fuse-ld=lld", *args]
    result = subprocess.run([tool, *args], check=False)
    sources = [sha256_file(Path(arg)) for arg in args if arg.endswith('.c') and Path(arg).is_file()]
    record = {"backend": family, "tool": tool, "argv": [tool, *args],
              "suite": os.environ.get("L001_TEST_SUITE"),
              "kind": "compile" if compile_call else "probe", "sourceHashes": sources,
              "exitStatus": result.returncode}
    with open(os.environ["L001_PARITY_TRACE"], 'a', encoding='utf-8') as stream:
        stream.write(json.dumps(record) + '\n')
    return result.returncode


def logged(command, path, cwd, env=None, timeout=TIMEOUT):
    with path.open('wb') as stream:
        result = subprocess.run(command, cwd=cwd, env=env, stdout=stream,
                                stderr=subprocess.STDOUT, timeout=timeout)
    if COMMAND_LOG is not None:
        with COMMAND_LOG.open('a') as stream:
            stream.write(json.dumps({'argv': command, 'cwd': str(cwd),
                                     'exitStatus': result.returncode, 'log': str(path),
                                     'logSha256': sha256_file(path)}) + '\n')
    require(path.stat().st_size <= LOG_LIMIT, f"oversized log: {path.name}")
    require(result.returncode == 0, f"command failed ({result.returncode}): {command}; log: {path}")


def encoded(data):
    return {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(),
            "base64": base64.b64encode(data).decode('ascii')}


def validate_observations(observations, expected_names):
    require([item.get('name') for item in observations] == expected_names,
            "comparison cases missing, duplicated, or reordered")
    for item in observations:
        profiles = item.get('profiles', {})
        require(set(profiles) == {'debug', 'release'}, "comparison profile missing")
        for profile, values in profiles.items():
            require(set(values) == {'gcc', 'clang'}, "comparison backend missing")
            require(values['gcc'] == values['clang'], f"output/status disagreement: {item['name']}/{profile}")
            value = values['gcc']
            require(type(value.get('status')) is int, "comparison exit status missing")
            for key in ('stdout', 'stderr'):
                raw = base64.b64decode(value[key]['base64'], validate=True)
                require(len(raw) == value[key]['bytes'] and hashlib.sha256(raw).hexdigest() ==
                        value[key]['sha256'], "comparison raw output is inconsistent")


def compare_matrix(root, workspace, compiler, tools):
    validate_inventory(root=root)
    observations = []
    directory = workspace / 'matrix'
    directory.mkdir()
    for item in CASES:
        name = item['group'] + '/' + item['name']
        source = root / 'tests/fixtures' / (name + '.l001')
        generated = directory / (name.replace('/', '-') + '.c')
        emitted = subprocess.run([str(compiler), 'emit', str(source)], capture_output=True, timeout=15)
        require(emitted.returncode == 0 and emitted.stdout and not emitted.stderr,
                f"matrix C emission failed: {name}")
        generated.write_bytes(emitted.stdout)
        observation = {'name': name, 'profiles': {}}
        for profile, optimize in (('debug', '-O0'), ('release', '-O2')):
            values = {}
            for family, tool in tools.items():
                binary = directory / (name.replace('/', '-') + '-' + profile + '-' + family)
                command = [tool, '-std=c17', optimize, '-fno-fast-math', '-ffp-contract=off',
                           *(['-fuse-ld=lld'] if family == 'clang' else []),
                           *['-D' + define for define in item['defines']], str(generated), '-o', str(binary)]
                logged(command, binary.with_suffix('.compile.log'), root, timeout=30)
                ran = subprocess.run([str(binary)], capture_output=True, timeout=10)
                require(ran.returncode == item['status'] and ran.stdout == b'' and
                        ran.stderr == item['stderr'], f"matrix defined result failed: {name}/{profile}/{family}")
                values[family] = {'status': ran.returncode, 'stdout': encoded(ran.stdout),
                                  'stderr': encoded(ran.stderr)}
            observation['profiles'][profile] = values
        observations.append(observation)
    validate_observations(observations, [item['group'] + '/' + item['name'] for item in CASES])
    return observations


def compare_diagnostics(root, workspace, compiler, tools):
    reports = []
    sources = [root / 'examples/m0_invalid.l001', root / 'examples/m0_reserved.l001']
    sources += sorted((root / 'tests/fixtures/scalar').glob('*.l001'))
    sources += sorted((root / 'tests/fixtures/conformance').glob('negative_*.l001'))
    for index, source in enumerate(sources):
        results = []
        for family, tool in tools.items():
            output = workspace / 'diagnostics' / f'{index}-{family}.json'
            output.parent.mkdir(exist_ok=True)
            ran = subprocess.run([str(compiler), 'build', str(source), '--diagnostics', 'json',
                                  '--cc', tool, '-o', str(output.with_suffix('.bin'))],
                                 capture_output=True, timeout=30)
            if ran.returncode == 0:
                continue
            require(ran.returncode == 1 and not ran.stderr, f"unexpected diagnostic result: {source}")
            report = json.loads(ran.stdout)
            require(report['status'] == 1 and report['diagnostics'] and
                    all(d['category'] == 'source' and d['span']['start'] < d['span']['end']
                        for d in report['diagnostics']), "source diagnostic code/span missing")
            output.write_bytes(ran.stdout)
            results.append({'status': ran.returncode, 'diagnostics': report['diagnostics']})
        if results:
            require(len(results) == 2 and results[0] == results[1], "cross-backend diagnostic disagreement")
            reports.append({'source': str(source.relative_to(root)), 'result': results[0]})
    require(reports, "zero diagnostic comparison cases")
    return reports


def run(root, workspace):
    global COMMAND_LOG
    COMMAND_LOG = workspace / 'commands.jsonl'
    privacy = source_privacy.validate(root)
    require(platform.system() == 'Linux' and platform.machine() == 'x86_64',
            "this gate currently verifies only the Linux x86-64 target model")
    tools = {name: shutil.which(name) for name in ('gcc', 'clang')}
    require(all(tools.values()) and shutil.which('ld.lld'), "GCC, Clang, or LLD is missing")
    versions = {}
    for name in ('gcc', 'clang', 'ld.lld'):
        result = subprocess.run([name, '--version'], capture_output=True, text=True, timeout=10)
        require(result.returncode == 0 and result.stdout.strip(), f"version unavailable: {name}")
        versions[name] = result.stdout.strip()
    require('clang version' in versions['clang'] and 'LLD' in versions['ld.lld'] and
            'gcc' in versions['gcc'].lower(), "unexpected tool versions; fake candidate is not evidence")
    suites = registry(root)
    with (workspace / 'source-privacy.json').open('x') as stream:
        stream.write(json.dumps(privacy, indent=2) + '\n')
    compiler = workspace / 'l001c'
    env = os.environ.copy()
    env.pop('L001_TEST_COMPILER', None)
    logged(['bash', str(root / 'tests/build_compiler.sh'), str(compiler)], workspace / 'compiler.log', root, env)
    logged([str(compiler), 'doctor', '--cc', tools['clang']], workspace / 'doctor.log', root)
    counts = {}
    traces = {}
    for family, tool in tools.items():
        wrapper = workspace / (family + '-l001-parity')
        wrapper.write_text('#!' + sys.executable + '\nimport runpy, sys\n' +
                           'sys.path.insert(0, ' + repr(str(Path(__file__).resolve().parent)) + ')\n' +
                           'runpy.run_path(' + repr(str(Path(__file__).resolve())) + ', run_name="__main__")\n')
        wrapper.chmod(0o755)
        trace = workspace / (family + '-native.jsonl')
        selected = env | {'L001_TEST_CC': str(wrapper), 'L001_PARITY_BACKEND': family,
                          'L001_PARITY_REAL_CC': tool, 'L001_PARITY_TRACE': str(trace),
                          'L001_TEST_COMPILER': str(compiler)}
        log = workspace / (family + '-suite.log')
        logged(['bash', str(root / 'tests/all.sh')], log, root, selected)
        counts[family] = parse_suite_log(log.read_text(), suites)
        traces[family] = read_trace(trace)
    require(counts['gcc'] == counts['clang'], "registered suite case counts disagree")
    audited = validate_traces(traces['gcc'], traces['clang'], native_suites(root, suites))
    matrix = compare_matrix(root, workspace, compiler, tools)
    diagnostics = compare_diagnostics(root, workspace, compiler, tools)
    require(source_privacy.validate(root) == privacy, "source privacy identity changed during parity")
    (workspace / 'observations.json').write_text(json.dumps(matrix, indent=2) + '\n')
    (workspace / 'diagnostics.json').write_text(json.dumps(diagnostics, indent=2) + '\n')
    with tarfile.open(workspace / 'matrix.tar.gz', 'w:gz') as archive:
        archive.add(workspace / 'matrix', arcname='matrix')
    files = [str(path.relative_to(root)) for path in sorted(root.rglob('*')) if path.is_file()
             and '__pycache__' not in path.parts and 'build' not in path.relative_to(root).parts
             and not path.is_relative_to(root / 'docs/evidence')]
    summary = {'version': 1, 'status': 'passed', 'target': 'Linux x86-64 host',
               'sourcePrivacy': privacy,
               'snapshotOrigin': json.loads((root / 'snapshot-origin.json').read_text()),
               'environment': platform.platform(), 'toolVersions': versions,
               'suiteCounts': counts, 'nativeCompileCounts': audited,
               'matrixCases': len(matrix) * 4, 'diagnosticCases': len(diagnostics),
               'sourceHashes': {name: sha256_file(root / name) for name in files},
               'approvedTargetDifferences': [],
               'scope': 'All registered assertions; selected-backend native suites are explicitly inventoried. Fixed-GCC isolated agent protocol tests are not Clang program evidence. Additional output/status and diagnostic comparisons are separate; not platform or benchmark proof.'}
    (workspace / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(f"CLANG_PARITY_SUITES={len(suites)}")
    print(f"L001_TOTAL_CASES={sum(counts['clang'].values())}")
    print(f"CLANG_PARITY_MATRIX_CASES={summary['matrixCases']}")


def prepare(root, workspace):
    privacy = source_privacy.validate(root)
    snapshot = workspace / 'source'
    snapshot.mkdir()
    for name in ('compiler', 'tests', 'examples', 'schemas', 'benchmarks', 'docs', '.github'):
        shutil.copytree(root / name, snapshot / name,
                        ignore=shutil.ignore_patterns('__pycache__', 'build'))
    shutil.copytree(root / 'experiments/seed-compiler', snapshot / 'experiments/seed-compiler',
                    ignore=shutil.ignore_patterns('__pycache__', 'build'))
    files = ['CMakeLists.txt', 'CMakePresets.json', '.gitignore', 'LICENSE-APACHE', 'LICENSE-MIT',
             'NOTICE', 'README.md', 'RFS_AI_Language_Codex_Astra_Design_v0_1.md']
    for name in files:
        shutil.copyfile(root / name, snapshot / name)
    doc_support.stage(root, snapshot)
    revision = subprocess.run(['git', '-C', str(root), 'rev-parse', 'HEAD'],
                              capture_output=True, text=True, timeout=10)
    changes = subprocess.run(['git', '-C', str(root), 'status', '--porcelain'],
                             capture_output=True, text=True, timeout=10)
    origin = {'baseRevision': revision.stdout.strip() if revision.returncode == 0 else None,
              'uncommittedSourceSnapshot': changes.returncode != 0 or bool(changes.stdout.strip()),
              'documentationIncludedLocally': True, 'cleanCheckoutCI': False}
    if privacy['kind'] == 'frozen-source':
        origin['baseRevision'] = None
        origin['uncommittedSourceSnapshot'] = True
        origin['parentIdentitySha256'] = privacy['identitySha256']
    (snapshot / 'snapshot-origin.json').write_text(json.dumps(origin, indent=2) + '\n')
    files = source_privacy.inventory(snapshot)
    if privacy['kind'] == 'frozen-source':
        parent = json.loads((root / source_privacy.IDENTITY).read_text())['files']
        metadata = {doc_support.MANIFEST, 'snapshot-origin.json'}
        require({n: r for n, r in files.items() if n not in metadata} ==
                {n: r for n, r in parent.items() if n not in metadata},
                "copied snapshot differs from reviewed parent inventory")
    pin = source_privacy.seal(snapshot, files, {
        'kind': 'derived-parity' if privacy['kind'] == 'frozen-source' else 'checkout-copy',
        'parentIdentitySha256': privacy.get('identitySha256'),
        'parentInventorySha256': privacy.get('inventorySha256')})
    source_privacy.validate(snapshot, pin=pin)
    plan = {'version': 1, 'gateId': 'l001-clang-lld',
            'tools': [{'name': name, 'argv': [name, '--version']}
                      for name in ('gcc', 'g++', 'clang', 'ld.lld', 'python3')],
            'commands': [{'argv': ['/usr/bin/env', source_privacy.PIN + '=' + pin,
                                  sys.executable, str(Path(__file__).resolve()), 'run',
                                  '--source-root', str(snapshot), '--workspace', str(workspace)],
                          'timeoutSeconds': 7200}],
            'artifacts': ['compiler.log', 'l001c', 'doctor.log', 'gcc-suite.log', 'clang-suite.log',
                          'gcc-native.jsonl', 'clang-native.jsonl', 'observations.json',
                          'diagnostics.json', 'summary.json', 'commands.jsonl', 'matrix.tar.gz',
                          'source-privacy.json']}
    path = workspace / 'plan.json'
    path.write_text(json.dumps(plan, indent=2) + '\n')
    print(path)


def main():
    if 'L001_PARITY_BACKEND' in os.environ and len(sys.argv) > 1 and sys.argv[1] not in ('prepare', 'run'):
        return native_main()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('prepare', 'run'))
    parser.add_argument('--source-root', type=Path, required=True)
    parser.add_argument('--workspace', type=Path, required=True)
    args = parser.parse_args()
    try:
        root, workspace = args.source_root.resolve(), args.workspace.resolve()
        require(workspace.is_dir(), "evidence workspace missing")
        if args.action == 'prepare':
            prepare(root, workspace)
        else:
            run(root, workspace)
        return 0
    except (ParityError, OSError, ValueError, KeyError, subprocess.TimeoutExpired) as exc:
        print(f'Clang parity failed: {exc}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
