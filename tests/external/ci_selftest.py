#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline validation probes; never dispatches or fetches GitHub Actions."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from copy import deepcopy
from unittest.mock import patch

from ci_gate import (CIGateError, JOB_NAME, MARKERS, WORKFLOW, local_revision,
                     validate_ci)
from evidence import DEFAULT_MANIFEST, ROOT, read_json, write_json_atomic
import ci_receipt
import local_suite


REPOSITORY = "example/l001"
REVISION = "a" * 40
RUN_ID = 12345
SUITES = ["tests/m0.sh", "tests/remaining.sh"]


def fixtures():
    run = {
        "id": RUN_ID, "repository": {"full_name": REPOSITORY},
        "head_sha": REVISION, "event": "workflow_dispatch",
        "path": WORKFLOW + "@main", "status": "completed",
        "conclusion": "success", "run_attempt": 1,
        "html_url": f"https://github.com/{REPOSITORY}/actions/runs/{RUN_ID}",
    }
    names = ("Run actions/checkout@v7", "Install local-suite prerequisites", "Record versions",
             "Capture committed source", "Build debug compiler", "Finalize clean GCC receipt",
             "Retain clean GCC artifacts", "Run counted GCC suite")
    job = {
        "id": 98765, "name": JOB_NAME, "run_id": RUN_ID,
        "head_sha": REVISION, "status": "completed", "conclusion": "success",
        "labels": ["ubuntu-24.04"],
        "html_url": f"https://github.com/{REPOSITORY}/actions/runs/{RUN_ID}/job/98765",
        "steps": [{"name": name, "status": "completed", "conclusion": "success"}
                  for name in names],
    }
    jobs = {"total_count": 1, "jobs": [job]}
    lines = [f"L001_CHECKOUT_SHA={REVISION}"]
    lines.extend(f"{key}=fixture-version-{index}" for index, key in enumerate(MARKERS))
    lines.append("L001_SUITE_BACKEND=gcc")
    for suite, count in zip(SUITES, (17, 3140)):
        lines.extend((f"L001_CASES={count}",
                      f"L001_SUITE_DURATION suite={suite} status=passed elapsed_ms=1 clock=fixture",
                      f"suite passed: {suite} ({count} cases)"))
    lines.extend(("L001_TOTAL_CASES=3157", "L001_CI_REPORT_SHA256=" + "a" * 64))
    log = "\n".join("2026-09-27T12:00:00.000Z " + line for line in lines)
    return run, jobs, log


class CIGateSelfTests(unittest.TestCase):
    def setUp(self):
        self.run, self.jobs, self.log = fixtures()

    def validate(self):
        return validate_ci(self.run, self.jobs, self.log, REPOSITORY, RUN_ID, REVISION, SUITES)

    def test_successful_fixture_yields_revision_url_versions_and_count(self):
        summary = self.validate()
        self.assertEqual(summary["revision"], REVISION)
        self.assertEqual(summary["runId"], RUN_ID)
        self.assertEqual(summary["totalCases"], 3157)
        self.assertEqual(len(summary["toolVersions"]), len(MARKERS))
        self.assertEqual(summary["status"], "passed")

    def test_wrong_revision_rejects(self):
        self.run["head_sha"] = "b" * 40
        with self.assertRaisesRegex(CIGateError, "revision mismatch"):
            self.validate()

    def test_wrong_repository_rejects(self):
        self.run["repository"]["full_name"] = "other/repo"
        with self.assertRaisesRegex(CIGateError, "repository mismatch"):
            self.validate()

    def test_wrong_workflow_rejects(self):
        self.run["path"] = ".github/workflows/other.yml@main"
        with self.assertRaisesRegex(CIGateError, "wrong workflow"):
            self.validate()

    def test_failed_run_rejects(self):
        self.run["conclusion"] = "failure"
        with self.assertRaisesRegex(CIGateError, "workflow run did not succeed"):
            self.validate()

    def test_missing_job_rejects(self):
        self.jobs = {"total_count": 0, "jobs": []}
        with self.assertRaisesRegex(CIGateError, "job is missing"):
            self.validate()

    def test_failed_job_rejects(self):
        self.jobs["jobs"][0]["conclusion"] = "failure"
        with self.assertRaisesRegex(CIGateError, "job did not succeed"):
            self.validate()

    def test_skipped_suite_step_rejects(self):
        self.jobs["jobs"][0]["steps"][-1]["conclusion"] = "skipped"
        with self.assertRaisesRegex(CIGateError, "Run counted GCC suite"):
            self.validate()

    def test_zero_case_count_rejects(self):
        self.log = self.log.replace("L001_TOTAL_CASES=3157", "L001_TOTAL_CASES=0")
        with self.assertRaisesRegex(CIGateError, "positive case count"):
            self.validate()

    def test_duplicate_case_count_rejects(self):
        self.log += "\nL001_TOTAL_CASES=3157"
        with self.assertRaisesRegex(CIGateError, "duplicate log marker"):
            self.validate()

    def test_missing_tool_version_rejects(self):
        self.log = self.log.replace("L001_TOOL_CMAKE=fixture-version-0", "missing")
        with self.assertRaisesRegex(CIGateError, "L001_TOOL_CMAKE"):
            self.validate()

    def test_checkout_sha_marker_rejects_mismatch(self):
        self.log = self.log.replace(f"L001_CHECKOUT_SHA={REVISION}",
                                    "L001_CHECKOUT_SHA=" + "b" * 40)
        with self.assertRaisesRegex(CIGateError, "checkout log revision mismatch"):
            self.validate()

    def test_dirty_local_checkout_rejects_before_remote(self):
        with patch("ci_gate.git", side_effect=[REVISION, "?? untracked.txt"]):
            with self.assertRaisesRegex(CIGateError, "dirty"):
                local_revision(ROOT, REPOSITORY)

    def test_remote_mismatch_rejects(self):
        with patch("ci_gate.git", side_effect=[REVISION, "", "git@github.com:other/repo.git"]):
            with self.assertRaisesRegex(CIGateError, "origin does not match"):
                local_revision(ROOT, REPOSITORY)

    def test_matching_git_ssh_remote_accepts(self):
        with patch("ci_gate.git", side_effect=[REVISION, "",
                                               "git@github.com:example/l001.git"]):
            self.assertEqual(local_revision(ROOT, REPOSITORY), REVISION)

    def test_log_marker_parser_accepts_ansi_color(self):
        self.log = self.log.replace("L001_TOOL_CMAKE=fixture-version-0",
                                    "\x1b[32mL001_TOOL_CMAKE=fixture-version-0\x1b[0m")
        self.assertEqual(self.validate()["toolVersions"]["cmake"], "fixture-version-0")

    def test_wrapper_without_credentials_marks_only_temp_gate_failed(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            manifest_path = base / "evidence/gates-v1.json"
            manifest = read_json(DEFAULT_MANIFEST)
            for gate in manifest["gates"]:
                gate["status"] = "unrun"
            write_json_atomic(manifest_path, manifest)
            original = DEFAULT_MANIFEST.read_bytes()
            env = os.environ.copy()
            env.pop("GH_TOKEN", None)
            env.pop("GITHUB_TOKEN", None)
            env.update({"L001_EVIDENCE_MANIFEST": str(manifest_path),
                        "L001_CI_STAGE_ROOT": str(base / "stage")})
            result = subprocess.run(["bash", str(ROOT / "tests/external/verify-ci.sh"),
                                     "clean-gcc"], cwd=ROOT, env=env,
                                    capture_output=True, text=True, timeout=30)
            self.assertNotEqual(result.returncode, 0)
            gate = next(x for x in read_json(manifest_path)["gates"]
                        if x["id"] == "l001-clean-ci")
            record = read_json(manifest_path.parent / gate["recordPath"])
            self.assertEqual(gate["status"], record["status"])
            self.assertEqual(gate["status"], "failed")
            self.assertIn("missing GitHub Actions read credential",
                          record["commands"][0]["stderr"]["preview"])
            self.assertEqual(DEFAULT_MANIFEST.read_bytes(), original)

    def test_workflow_has_clean_revision_and_tool_markers(self):
        import yaml
        workflow = yaml.safe_load((ROOT / WORKFLOW).read_text())
        steps = workflow["jobs"][JOB_NAME]["steps"]
        names = {step.get("name") for step in steps}
        self.assertIn("Run counted GCC suite", names)
        self.assertIn("Record versions", names)
        version_script = next(step["run"] for step in steps
                              if step.get("name") == "Record versions")
        self.assertIn("git status --porcelain --untracked-files=all", version_script)
        self.assertIn("L001_CHECKOUT_SHA", version_script)
        for key in MARKERS:
            self.assertIn(key, version_script)

    def test_total_alone_cannot_pass(self):
        self.log = "\n".join(line for line in self.log.splitlines() if not any(
            marker in line for marker in ("L001_CASES=", "L001_SUITE_DURATION", "suite passed:")))
        with self.assertRaises(CIGateError): self.validate()

    def test_missing_committed_registry_rejects(self):
        with self.assertRaises(CIGateError):
            validate_ci(self.run, self.jobs, self.log, REPOSITORY, RUN_ID, REVISION)

    def test_omitted_unknown_duplicate_and_reordered_suites_reject(self):
        for registry in (SUITES[:1], SUITES + ["tests/new.sh"], SUITES[::-1], SUITES + SUITES):
            with self.subTest(registry=registry), self.assertRaises(CIGateError):
                validate_ci(self.run, self.jobs, self.log, REPOSITORY, RUN_ID, REVISION, registry)

    def test_zero_failed_and_mismatched_suite_reports_reject(self):
        original = self.log
        for old, new in (("L001_CASES=17", "L001_CASES=0"), ("status=passed", "status=failed"),
                         ("(17 cases)", "(18 cases)"), ("L001_TOTAL_CASES=3157", "L001_TOTAL_CASES=3158")):
            self.log = original.replace(old, new)
            with self.subTest(new=new), self.assertRaises(CIGateError): self.validate()

    def test_missing_backend_and_truncated_results_reject(self):
        original = self.log
        for value in (original.replace("L001_SUITE_BACKEND=gcc", "L001_SUITE_BACKEND=clang"),
                      original.split("L001_TOTAL_CASES=")[0]):
            self.log = value
            with self.assertRaises(CIGateError): self.validate()

    def test_missing_duplicated_or_malformed_receipt_hash_rejects(self):
        original = self.log
        for value in (original.replace("L001_CI_REPORT_SHA256=", "MISSING="),
                      original + "\nL001_CI_REPORT_SHA256=" + "a"*64,
                      original.replace("a"*64, "not-a-hash")):
            self.log = value
            with self.assertRaises(CIGateError): self.validate()

    def test_wrong_runner_and_missing_artifact_step_reject(self):
        self.jobs['jobs'][0]['labels'] = ['windows-2022']
        with self.assertRaises(CIGateError): self.validate()
        self.jobs['jobs'][0]['labels'] = ['ubuntu-24.04']
        self.jobs['jobs'][0]['steps'] = [step for step in self.jobs['jobs'][0]['steps']
                                        if step['name'] != 'Retain clean GCC artifacts']
        with self.assertRaises(CIGateError): self.validate()


class ReceiptTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.directory = Path(self.temporary.name)
        self.source = {'revision': REVISION, 'registry': SUITES,
                       'files': {'tests/all.sh': {'sha256': 'a'*64}},
                       'requiredInputs': {'tests/all.sh': 'a'*64}}
        raw = '\n'.join(line.split(' ', 1)[1] for line in fixtures()[2].splitlines()) + '\n'
        self.coverage = local_suite.parse_aggregate(raw, SUITES)
        for name in ci_receipt.FILES:
            path = self.directory / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b'fixture\n')
        for name in ('source-before.json', 'source-after.json'):
            ci_receipt.write(self.directory/name, self.source)
        (self.directory/'suite/stdout.log').write_text(raw)
        (self.directory/'suite/stderr.log').write_bytes(b'')
        (self.directory/'compiler/l001c').write_bytes(b'\x7fELF synthetic offline fixture; never executed')
        ci_receipt.write(self.directory/'build-tools.json', {
            name:{'path':'/fixture/'+name, 'argv':['/fixture/'+name,'--version'],
                  'exit_status':0, 'stdout':'fixture version', 'sha256':'a'*64} for name in ('cmake','ninja')})
        cache = {name:'' for name in ci_receipt.CONFIG_KEYS}
        cache.update(CMAKE_BUILD_TYPE='Debug', CMAKE_GENERATOR='Ninja', CMAKE_CXX_COMPILER='/fixture/c++')
        ci_receipt.write(self.directory/'build-config.json', {'cache':cache,'compilerSha256':'a'*64})
        revision = {'revision': REVISION, 'dirty': False, 'available': True}
        receipt = {'version': 1, 'kind': 'l001-full-gcc-suite', 'status': 'passed',
                   'root': '/fixture', 'cwd': '/fixture', 'argv': local_suite.COMMAND,
                   'registry': SUITES, 'inputs_before': self.source['requiredInputs'],
                   'inputs_after': self.source['requiredInputs'], 'git_before': revision,
                   'git_after': revision, 'exit_status': 0, 'timed_out': False,
                   'timeout_seconds': 2700, 'elapsed_ns': 1,
                   'environment': {'system': 'Linux', 'machine': 'x86_64',
                                   'variables': dict(local_suite.ENVIRONMENT), 'compiler_override_removed': True},
                   'tools': {name: {'path': '/fixture/'+name, 'argv': ['/fixture/'+name, '--version'],
                                    'exit_status': 0, 'stdout': 'fixture version', 'sha256': 'a'*64}
                             for name in local_suite.TOOLS}, 'coverage': self.coverage,
                   'stdout': local_suite.artifact(self.directory/'suite/stdout.log'),
                   'stderr': local_suite.artifact(self.directory/'suite/stderr.log')}
        ci_receipt.write(self.directory/'suite/receipt.json', receipt)
        self.report = {'version': 1, 'kind': 'l001-clean-ci-receipt', 'status': 'passed',
                       'ciIdentity': {'repository': REPOSITORY, 'runId': RUN_ID,
                                      'runAttempt': 1, 'job': JOB_NAME},
                       'source': self.source, 'executionRoot': '/fixture',
                       'host': {'system': 'Linux', 'machine': 'x86_64'},
                       'environment': dict(local_suite.ENVIRONMENT), 'coverage': self.coverage,
                       'buildCommands': [{'step': step, 'argv': argv, 'exitStatus': 0, 'timedOut': False,
                                          'elapsedNs': 1, 'log': step+'.log'}
                                         for step, argv in ci_receipt.COMMANDS.items()]}
        self.rebind()

    def rebind(self):
        self.report['artifacts'] = [ci_receipt.metadata(self.directory/n, self.directory)
                                    for n in sorted(ci_receipt.FILES)]
        ci_receipt.write(self.directory/'report.json', self.report)

    def validate(self):
        return ci_receipt.validate_report(self.report, self.directory, self.source)

    def mutate_receipt(self, change):
        path = self.directory/'suite/receipt.json'
        value = ci_receipt.read(path)
        change(value)
        ci_receipt.write(path, value)
        self.rebind()

    def test_complete_offline_fixture(self):
        self.assertEqual(self.validate(), self.coverage)

    def test_missing_artifact_rejects(self):
        (self.directory/'compiler/l001c').unlink()
        with self.assertRaises(ValueError): self.validate()

    def test_tampered_artifact_rejects(self):
        (self.directory/'configure.log').write_text('changed')
        with self.assertRaises(ValueError): self.validate()

    def test_extra_artifact_rejects(self):
        (self.directory/'unreviewed-report.json').write_text('{}')
        with self.assertRaises(ValueError): self.validate()

    def test_wrong_source_and_unpublished_input_reject(self):
        for field in ('files', 'requiredInputs'):
            wrong = deepcopy(self.source)
            wrong[field]['ignored-fixture'] = 'b'*64
            with self.subTest(field=field), self.assertRaises(ValueError):
                ci_receipt.validate_report(self.report, self.directory, wrong)

    def test_changed_after_source_rejects(self):
        ci_receipt.write(self.directory/'source-after.json', dict(self.source, revision='b'*40))
        self.rebind()
        with self.assertRaises(ValueError): self.validate()

    def test_failed_or_unrun_receipt_rejects(self):
        for status in ('failed', 'unrun', 'prepared'):
            self.report['status'] = status
            with self.assertRaises(ValueError): self.validate()

    def test_failed_and_timed_out_build_rejects(self):
        for key, value in (('exitStatus', 1), ('timedOut', True), ('argv', ['true'])):
            report = deepcopy(self.report)
            report['buildCommands'][0][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                ci_receipt.validate_report(report, self.directory, self.source)

    def test_compile_only_report_rejects(self):
        self.mutate_receipt(lambda r:r.update(coverage={}, argv=['cmake', '--build', '.']))
        with self.assertRaises(ValueError): self.validate()

    def test_timeout_partial_dirty_and_changed_source_receipts_reject(self):
        original = ci_receipt.read(self.directory/'suite/receipt.json')
        for change in (lambda r:r.update(timed_out=True), lambda r:r.update(elapsed_ns=2700*10**9+1),
                       lambda r:r.update(registry=SUITES[:1]),
                       lambda r:r.update(git_after=dict(r['git_after'], dirty=True)),
                       lambda r:r.update(inputs_after={})):
            ci_receipt.write(self.directory/'suite/receipt.json', original)
            self.mutate_receipt(change)
            with self.assertRaises(ValueError): self.validate()

    def test_missing_tool_hash_rejects(self):
        self.mutate_receipt(lambda r:r['tools']['gcc'].update(sha256='not-a-hash'))
        with self.assertRaises(ValueError): self.validate()

    def test_fake_compiler_text_rejects_even_when_rehashed(self):
        (self.directory/'compiler/l001c').write_text('fake compiler')
        self.rebind()
        with self.assertRaises(ValueError): self.validate()

    def test_wrong_host_or_backend_rejects(self):
        for change in (lambda r:r['host'].update(system='Windows'),
                       lambda r:r['environment'].update(L001_TEST_CC='clang')):
            report = deepcopy(self.report)
            change(report)
            with self.assertRaises(ValueError): ci_receipt.validate_report(report, self.directory, self.source)

    def test_symlinked_log_rejects(self):
        path = self.directory/'build.log'
        path.unlink()
        path.symlink_to(self.directory/'configure.log')
        self.rebind()
        with self.assertRaises(ValueError): self.validate()

    def test_missing_ci_attempt_identity_rejects(self):
        self.report['ciIdentity'].pop('runAttempt')
        with self.assertRaises(ValueError): self.validate()

    def test_cli_suite_separator_dispatches_exact_aggregate(self):
        with patch('sys.argv', ['ci_receipt.py', 'suite', '--', 'bash', 'tests/all.sh']), \
                patch.object(ci_receipt, 'suite') as run:
            self.assertEqual(ci_receipt.main(), 0)
            run.assert_called_once_with(ci_receipt.ROOT, ['bash', 'tests/all.sh'])

    def test_cli_does_not_dispatch_filtered_or_different_command(self):
        for argv in (['bash', 'tests/m0.sh'], ['true'], ['bash', 'tests/all.sh', 'tests/m0.sh']):
            with patch('sys.argv', ['ci_receipt.py', 'suite', '--', *argv]), \
                    patch.object(ci_receipt, 'suite') as run:
                self.assertEqual(ci_receipt.main(), 1)
                run.assert_not_called()

    def test_working_bytes_checked_against_committed_blob(self):
        folder = self.directory/'source'
        folder.mkdir()
        path = folder/'file.txt'
        data = b'original\n'
        path.write_bytes(data)
        blob = ci_receipt.hashlib.sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()
        tree = ('100644 blob '+blob+'\tfile.txt\0').encode()
        def git(root, *args):
            return REVISION.encode() if args[0]=='rev-parse' else b'' if args[0]=='status' else tree
        inputs = {'file.txt': ci_receipt.local_suite.sha_file(path)}
        with patch.object(ci_receipt, 'git', side_effect=git), \
                patch.object(local_suite, 'snapshot_inputs', return_value=inputs), \
                patch.object(local_suite, 'load_registry', return_value=SUITES):
            self.assertEqual(ci_receipt.source_inventory(folder)['requiredInputs'], inputs)
            path.write_bytes(b'changed despite a clean status')
            with self.assertRaises(ValueError): ci_receipt.source_inventory(folder)

    def test_ignored_required_fixture_cannot_be_published_by_hash_alone(self):
        folder = self.directory/'source'
        folder.mkdir()
        with patch.object(ci_receipt, 'git', side_effect=[REVISION.encode(), b'', b'']), \
                patch.object(local_suite, 'snapshot_inputs', return_value={'ignored.txt':'a'*64}):
            with self.assertRaisesRegex(ValueError, 'unpublished or ignored'):
                ci_receipt.source_inventory(folder)

    def test_forbidden_or_symlink_git_tree_input_rejects(self):
        for mode, name in (('100644', 'codexbell.phase-8.json'), ('120000', 'link'),
                           ('100644', '.env.private'), ('100644', 'docs/evidence/records/private.json')):
            tree = (mode+' blob '+'a'*40+'\t'+name+'\0').encode()
            with patch.object(ci_receipt, 'git', side_effect=[REVISION.encode(), b'', tree]), \
                    self.assertRaises(ValueError):
                ci_receipt.source_inventory(self.directory)

    def test_missing_flags_and_build_tool_hash_reject(self):
        config = self.directory/'build-config.json'
        value = ci_receipt.read(config)
        value['cache'].pop('CMAKE_CXX_FLAGS_DEBUG')
        ci_receipt.write(config, value)
        self.rebind()
        with self.assertRaises(ValueError): self.validate()

    def test_incomplete_build_tools_reject_even_when_rehashed(self):
        path = self.directory/'build-tools.json'
        value = ci_receipt.read(path)
        value['cmake']['sha256'] = 'missing'
        ci_receipt.write(path, value)
        self.rebind()
        with self.assertRaises(ValueError): self.validate()

    def test_capture_rejects_preexisting_compiler_without_building(self):
        (self.directory/'build/debug').mkdir(parents=True)
        with patch.object(ci_receipt, 'source_inventory') as snapshot:
            with self.assertRaisesRegex(ValueError, 'preexisting compiler'):
                ci_receipt.capture(self.directory)
            snapshot.assert_not_called()

    def test_malformed_artifact_inventory_rejects(self):
        self.report['artifacts'][0] = None
        with self.assertRaises(ValueError): self.validate()


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    result = unittest.TextTestRunner(stream=sys.stdout, verbosity=1).run(suite)
    if not result.wasSuccessful():
        sys.exit(1)
    print(f"L001_CASES={result.testsRun}")
