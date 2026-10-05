#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted fail-closed parity probes; do not execute the external gate."""

import copy
import unittest
from unittest.mock import patch

from clang_parity import (ParityError, encoded, native_suites, parse_suite_log,
                          registry, ROOT, run, validate_observations, validate_traces)


class ParityTests(unittest.TestCase):
    def setUp(self):
        self.suites = ['tests/m0.sh']
        self.log = 'suite passed: tests/m0.sh (17 cases)\nL001_TOTAL_CASES=17\n'
        self.gcc = [{'backend': 'gcc', 'kind': 'compile', 'suite': 'tests/m0.sh',
                     'argv': ['gcc', 'p.c'], 'exitStatus': 0, 'sourceHashes': ['abc']}]
        self.clang = [self.gcc[0] | {'backend': 'clang', 'argv': ['clang', '-fuse-ld=lld', 'p.c']}]
        value = {'status': 101, 'stdout': encoded(b''), 'stderr': encoded(b'trap\n')}
        self.observations = [{'name': 'trap', 'profiles': {
            profile: {'gcc': copy.deepcopy(value), 'clang': copy.deepcopy(value)}
            for profile in ('debug', 'release')}}]

    def test_registry_and_native_inventory(self):
        suites = registry(ROOT)
        required = native_suites(ROOT, suites)
        self.assertIn('tests/m0.sh', required)
        self.assertIn('tests/agent_harness.sh', required)
        self.assertNotIn('tests/parser.sh', required)
        self.assertIn('tests/external_clang.sh', suites)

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
        self.clang[0]['sourceHashes'] = ['different']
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
    result = unittest.TextTestRunner(verbosity=1).run(unittest.defaultTestLoader.loadTestsFromTestCase(ParityTests))
    if not result.wasSuccessful():
        raise SystemExit(1)
    print(f'L001_CASES={result.testsRun}')
