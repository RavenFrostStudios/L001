#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted fail-closed parity probes; do not execute the external gate."""

import copy
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch

from clang_parity import (ParityError, encoded, native_suites, parse_suite_log, prepare,
                          registry, ROOT, run, validate_observations, validate_traces)
import doc_support
import source_privacy


class DocSupportTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="l001-doc-support-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name) / "root"
        self.snapshot = Path(self.temporary.name) / "snapshot"
        self.root.mkdir()
        self.snapshot.mkdir()
        (self.root / "docs/decisions").mkdir(parents=True)
        (self.root / "build/history").mkdir(parents=True)
        (self.root / "build/history/report.json").write_bytes(b'{"real":true}\n')
        (self.root / "README.md").write_text("[report](build/history/report.json)\n")

    def stage(self):
        shutil.copyfile(self.root / "README.md", self.snapshot / "README.md")
        shutil.copytree(self.root / "docs", self.snapshot / "docs")
        return doc_support.stage(self.root, self.snapshot)

    def test_real_artifact_bytes_and_hashes_are_staged(self):
        manifest = self.stage()
        self.assertEqual((self.snapshot / "build/history/report.json").read_bytes(), b'{"real":true}\n')
        self.assertEqual(manifest["files"], {"build/history/report.json":
                                            doc_support.sha_file(self.root / "build/history/report.json")})
        self.assertEqual(json.loads((self.snapshot / doc_support.MANIFEST).read_text()), manifest)

    def test_missing_referenced_artifact_rejected(self):
        (self.root / "build/history/report.json").unlink()
        with self.assertRaises(doc_support.SupportError):
            doc_support.collect(self.root)

    def test_url_decoded_build_path(self):
        (self.root / "build/history/space name.json").write_bytes(b"unicode bytes\xc3\xa9\n")
        (self.root / "README.md").write_text("[report](build/history/space%20name.json#ignored)\n")
        self.assertIn("build/history/space name.json", self.stage()["files"])

    def test_remote_links_do_not_require_access(self):
        (self.root / "README.md").write_text("[a](https://invalid.example/x) [b](mailto:nobody@example.test)\n")
        self.assertEqual(doc_support.collect(self.root)["files"], {})

    def test_decoded_escape_rejected(self):
        (self.root / "README.md").write_text("[bad](%2e%2e/outside.json)\n")
        with self.assertRaises(doc_support.SupportError):
            doc_support.collect(self.root)

    def test_symlinked_artifact_rejected(self):
        (self.root / "build/history/link.json").symlink_to("report.json")
        (self.root / "README.md").write_text("[bad](build/history/link.json)\n")
        with self.assertRaises(doc_support.SupportError):
            doc_support.collect(self.root)

    def test_symlinked_parent_rejected(self):
        (self.root / "build/link").symlink_to("history", target_is_directory=True)
        (self.root / "README.md").write_text("[bad](build/link/report.json)\n")
        with self.assertRaises(doc_support.SupportError):
            doc_support.collect(self.root)

    def test_bounded_file_count(self):
        (self.root / "build/history/second.json").write_text("{}")
        (self.root / "README.md").write_text("[history](build/history)\n")
        with self.assertRaises(doc_support.SupportError):
            doc_support.collect(self.root, max_files=1)

    def test_bounded_byte_count(self):
        with self.assertRaises(doc_support.SupportError):
            doc_support.collect(self.root, max_bytes=1)

    def test_hash_read_is_bounded_even_without_stat_check(self):
        with self.assertRaises(doc_support.SupportError):
            doc_support.sha_file(self.root / "build/history/report.json", byte_limit=1)

    def test_duplicate_links_are_counted_once(self):
        (self.root / "docs/note.md").write_text("[same](../build/history/report.json)\n")
        self.assertEqual(len(doc_support.collect(self.root, max_files=1)["files"]), 1)

    def test_directory_tree_is_preserved(self):
        (self.root / "build/history/nested").mkdir()
        (self.root / "build/history/nested/notes.txt").write_text("full contents\n")
        (self.root / "README.md").write_text("[history](build/history)\n")
        self.assertEqual(len(self.stage()["files"]), 2)
        self.assertEqual((self.snapshot / "build/history/nested/notes.txt").read_text(), "full contents\n")

    def test_empty_linked_directory_is_preserved(self):
        (self.root / "build/empty").mkdir()
        (self.root / "README.md").write_text("[empty](build/empty)\n")
        self.assertEqual(self.stage()["directories"], ["build/empty"])
        self.assertTrue((self.snapshot / "build/empty").is_dir())

    def test_conflicting_artifact_not_overwritten(self):
        (self.snapshot / "build/history").mkdir(parents=True)
        path = self.snapshot / "build/history/report.json"
        path.write_bytes(b"different")
        with self.assertRaises(doc_support.SupportError):
            self.stage()
        self.assertEqual(path.read_bytes(), b"different")

    def test_fabricated_manifest_rejected(self):
        manifest = self.stage()
        manifest["files"]["build/history/report.json"] = "0" * 64
        with self.assertRaises(doc_support.SupportError):
            doc_support.validate(self.snapshot, manifest, current_root=self.root)

    def test_modified_staged_artifact_rejected(self):
        manifest = self.stage()
        (self.snapshot / "build/history/report.json").write_bytes(b"changed")
        with self.assertRaises(doc_support.SupportError):
            doc_support.validate(self.snapshot, manifest, current_root=self.root)

    def test_missing_staged_artifact_rejected(self):
        manifest = self.stage()
        (self.snapshot / "build/history/report.json").unlink()
        with self.assertRaises(doc_support.SupportError):
            doc_support.validate(self.snapshot, manifest, current_root=self.root)

    def test_modified_current_artifact_rejected(self):
        manifest = self.stage()
        (self.root / "build/history/report.json").write_bytes(b"changed")
        with self.assertRaises(doc_support.SupportError):
            doc_support.validate(self.snapshot, manifest, current_root=self.root)

    def test_existing_manifest_not_overwritten(self):
        self.stage()
        with self.assertRaises(doc_support.SupportError):
            doc_support.stage(self.root, self.snapshot)


class ParityTests(unittest.TestCase):
    def setUp(self):
        self.suites = ['tests/m0.sh']
        self.log = 'suite passed: tests/m0.sh (17 cases)\nL001_TOTAL_CASES=17\n'
        self.gcc = [{'backend': 'gcc', 'kind': 'compile', 'suite': 'tests/m0.sh',
                     'argv': ['gcc', 'p.c'], 'exitStatus': 0, 'sourceHashes': ['a' * 64]}]
        self.clang = [self.gcc[0] | {'backend': 'clang', 'argv': ['clang', '-fuse-ld=lld', 'p.c']}]
        value = {'status': 101, 'stdout': encoded(b''), 'stderr': encoded(b'trap\n')}
        self.observations = [{'name': 'trap', 'profiles': {
            profile: {'gcc': copy.deepcopy(value), 'clang': copy.deepcopy(value)}
            for profile in ('debug', 'release')}}]

    def test_registry_and_native_inventory(self):
        suites = registry(ROOT)
        required = native_suites(ROOT, suites)
        self.assertIn('tests/m0.sh', required)
        self.assertIn('tests/parser.sh', required)
        self.assertIn('tests/agent_harness.sh', required)
        self.assertNotIn('tests/source_lexer.sh', required)
        self.assertIn('tests/external_clang.sh', suites)

    def test_python_drivers_are_in_native_inventory(self):
        required = native_suites(ROOT, registry(ROOT))
        self.assertIn('tests/library_check.sh', required)
        self.assertIn('tests/numeric_consistency.sh', required)
        self.assertNotIn('tests/constant_tools.sh', required)
        self.assertNotIn('tests/agent_comparison.sh', required)

    def test_new_unclassified_suite_rejects(self):
        with self.assertRaisesRegex(ParityError, 'classify every registered'):
            native_suites(ROOT, registry(ROOT) + ['tests/unreviewed.sh'])

    def test_duplicate_native_classification_rejects(self):
        inventory = json.loads((ROOT / 'tests/external/native-suite-inventory-v1.json').read_text())
        inventory['nonNative'].append('tests/m0.sh')
        suites = registry(ROOT)
        with patch('clang_parity.json.loads', return_value=inventory):
            with self.assertRaisesRegex(ParityError, 'classify every registered'):
                native_suites(ROOT, suites)

    def test_prepare_retains_seed_suite_inputs(self):
        with tempfile.TemporaryDirectory() as directory, redirect_stdout(io.StringIO()):
            workspace = Path(directory)
            prepare(ROOT, workspace)
            relative = Path('experiments/seed-compiler/src/main.l001')
            self.assertEqual((workspace / 'source' / relative).read_bytes(),
                             (ROOT / relative).read_bytes())
            plan = json.loads((workspace / 'plan.json').read_text())
            prefix = source_privacy.PIN + '='
            pins = [arg[len(prefix):] for arg in plan['commands'][0]['argv'] if arg.startswith(prefix)]
            self.assertEqual(len(pins), 1)
            context = source_privacy.validate(workspace / 'source', pin=pins[0])
            self.assertEqual(context['kind'], 'frozen-source')
            self.assertIn('source-privacy.json', plan['artifacts'])

    def frozen_fixture(self, base):
        root = base / 'parent'
        root.mkdir()
        for name in ('compiler', 'tests', 'examples', 'schemas', 'benchmarks', 'docs', '.github',
                     'experiments/seed-compiler'):
            (root / name).mkdir(parents=True, exist_ok=True)
        for name in ('CMakeLists.txt', 'CMakePresets.json', '.gitignore', 'LICENSE-APACHE',
                     'LICENSE-MIT', 'NOTICE', 'README.md',
                     'RFS_AI_Language_Codex_Astra_Design_v0_1.md'):
            (root / name).write_text('fixture\n')
        pin = source_privacy.seal(root, source_privacy.inventory(root), {'kind': 'reviewed-publication'})
        workspace = base / 'run'
        workspace.mkdir()
        return root, pin, workspace

    def test_prepare_binds_copied_parent_inventory_and_child_pin(self):
        with tempfile.TemporaryDirectory() as directory, redirect_stdout(io.StringIO()):
            root, pin, workspace = self.frozen_fixture(Path(directory))
            with patch.dict('os.environ', {source_privacy.PIN: pin}):
                prepare(root, workspace)
            child = json.loads((workspace / 'source' / source_privacy.IDENTITY).read_text())
            self.assertEqual(child['origin']['parentIdentitySha256'], pin)
            self.assertEqual(child['origin']['kind'], 'derived-parity')
            self.assertEqual(child['files']['README.md'], source_privacy.inventory(root)['README.md'])

    def test_prepare_rejects_missing_or_stale_parent_pin_before_copy(self):
        with tempfile.TemporaryDirectory() as directory:
            root, _, workspace = self.frozen_fixture(Path(directory))
            for pin in ('', '0' * 64):
                with patch.dict('os.environ', {source_privacy.PIN: pin}):
                    with self.assertRaises(source_privacy.PrivacyError):
                        prepare(root, workspace)
                self.assertFalse((workspace / 'source').exists())

    def test_prepare_rejects_changed_copy_instead_of_resealing_it(self):
        with tempfile.TemporaryDirectory() as directory, redirect_stdout(io.StringIO()):
            root, pin, workspace = self.frozen_fixture(Path(directory))
            copyfile = shutil.copyfile
            def changed(source, target, *args, **kwargs):
                result = copyfile(source, target, *args, **kwargs)
                if Path(source) == root / 'README.md':
                    Path(target).write_text('tampered copy\n')
                return result
            with patch.dict('os.environ', {source_privacy.PIN: pin}), \
                    patch('clang_parity.shutil.copyfile', side_effect=changed):
                with self.assertRaisesRegex(ParityError, 'reviewed parent'):
                    prepare(root, workspace)

    def test_counted_log(self):
        self.assertEqual(parse_suite_log(self.log, self.suites), {'tests/m0.sh': 17})

    def test_missing_suite(self):
        with self.assertRaises(ParityError):
            parse_suite_log('L001_TOTAL_CASES=17\n', self.suites)

    def test_zero_count(self):
        with self.assertRaises(ParityError):
            parse_suite_log(self.log.replace('17', '0'), self.suites)

    def test_duplicate_count(self):
        with self.assertRaises(ParityError):
            parse_suite_log(self.log + self.log, self.suites)

    def test_mismatched_total(self):
        with self.assertRaises(ParityError):
            parse_suite_log(self.log.replace('TOTAL_CASES=17', 'TOTAL_CASES=18'), self.suites)

    def test_audited_native_calls(self):
        self.assertEqual(validate_traces(self.gcc, self.clang, self.suites), {'tests/m0.sh': 1})

    def test_malformed_native_source_hash_rejected(self):
        for value in ('not-a-sha256', '', 'g' * 64, None, 123):
            with self.subTest(value=value):
                gcc = copy.deepcopy(self.gcc)
                gcc[0]['sourceHashes'] = [value]
                with self.assertRaises(ParityError):
                    validate_traces(gcc, self.clang, self.suites)

    def test_native_hash_container_must_be_a_list(self):
        for value in ('a' * 64, {'hash': 'a' * 64}, None):
            with self.subTest(value=value):
                gcc = copy.deepcopy(self.gcc)
                gcc[0]['sourceHashes'] = value
                with self.assertRaises(ParityError):
                    validate_traces(gcc, self.clang, self.suites)

    def test_unknown_trace_cannot_hide_beside_valid_compiles(self):
        extra = copy.deepcopy(self.gcc[0])
        extra['kind'] = 'fabricated'
        with self.assertRaises(ParityError):
            validate_traces(self.gcc + [extra], self.clang, self.suites)

    def test_native_argv_must_be_nonempty_strings(self):
        for value in ([], ['gcc', None], ['gcc', ''], ['gcc', 42]):
            with self.subTest(value=value):
                gcc = copy.deepcopy(self.gcc)
                gcc[0]['argv'] = value
                with self.assertRaises(ParityError):
                    validate_traces(gcc, self.clang, self.suites)

    def test_malformed_probe_cannot_hide_beside_valid_compiles(self):
        extra = {'backend': 'gcc', 'kind': 'probe', 'suite': 'tests/m0.sh',
                 'argv': ['gcc', '--version'], 'exitStatus': '0', 'sourceHashes': []}
        with self.assertRaises(ParityError):
            validate_traces(self.gcc + [extra], self.clang, self.suites)

    def test_missing_clang_calls(self):
        with self.assertRaises(ParityError):
            validate_traces(self.gcc, [], self.suites)

    def test_m0_only_cannot_cover_full_registry(self):
        with self.assertRaises(ParityError):
            validate_traces(self.gcc, self.clang, ['tests/m0.sh', 'tests/records.sh'])

    def test_omitted_native_case(self):
        with self.assertRaises(ParityError):
            validate_traces(self.gcc * 2, self.clang, self.suites)

    def test_native_failure_disagreement(self):
        failed = self.clang[0] | {'exitStatus': 1}
        with self.assertRaises(ParityError):
            validate_traces(self.gcc * 2, [self.clang[0], failed], self.suites)

    def test_missing_lld(self):
        self.clang[0]['argv'] = ['clang', 'p.c']
        with self.assertRaises(ParityError):
            validate_traces(self.gcc, self.clang, self.suites)

    def test_wrong_backend(self):
        with self.assertRaises(ParityError):
            validate_traces(self.gcc, self.gcc, self.suites)

    def test_no_successful_compile(self):
        self.clang[0]['exitStatus'] = 1
        with self.assertRaises(ParityError):
            validate_traces(self.gcc, self.clang, self.suites)

    def test_different_source(self):
        self.clang[0]['sourceHashes'] = ['b' * 64]
        with self.assertRaises(ParityError):
            validate_traces(self.gcc, self.clang, self.suites)

    def test_comparison_outputs(self):
        validate_observations(self.observations, ['trap'])

    def test_output_mismatch(self):
        self.observations[0]['profiles']['release']['clang']['stdout'] = encoded(b'bad')
        with self.assertRaises(ParityError):
            validate_observations(self.observations, ['trap'])

    def test_missing_profile(self):
        del self.observations[0]['profiles']['release']
        with self.assertRaises(ParityError):
            validate_observations(self.observations, ['trap'])

    def test_missing_case(self):
        with self.assertRaises(ParityError):
            validate_observations([], ['trap'])

    def test_fabricated_raw_hash(self):
        for value in self.observations[0]['profiles']['debug'].values():
            value['stderr']['sha256'] = '0' * 64
        with self.assertRaises(ParityError):
            validate_observations(self.observations, ['trap'])

    def test_missing_tools(self):
        with patch('clang_parity.shutil.which', return_value=None):
            with self.assertRaisesRegex(ParityError, 'missing'):
                run(ROOT, ROOT)

    def test_missing_lld_tool(self):
        with patch('clang_parity.shutil.which', side_effect=lambda name: None if name == 'ld.lld' else name):
            with self.assertRaisesRegex(ParityError, 'missing'):
                run(ROOT, ROOT)


if __name__ == '__main__':
    suite = unittest.TestSuite(unittest.defaultTestLoader.loadTestsFromTestCase(cls)
                               for cls in (ParityTests, DocSupportTests))
    result = unittest.TextTestRunner(verbosity=1).run(suite)
    if not result.wasSuccessful():
        raise SystemExit(1)
    print(f'L001_CASES={result.testsRun}')
