#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Local recovery policy tests. Synthetic records are never qualification evidence."""
from copy import deepcopy
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'benchmarks/agent'))
import pilot_fixture_recovery as recovery
import pilot_fixture_index as coverage
q=recovery.q


class RecoveryTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(prefix='recovery-unit-',dir=ROOT/'build')
        self.addCleanup(self.tmp.cleanup)
        self.base=Path(self.tmp.name)/'base';self.base.mkdir()
        command={'argv':['synthetic-unit-command'],'exit_status':0,'timed_out':False,'output_truncated':False,'stdout':'3\n','stderr':''}
        item={'profile':'debug','build':None,'run':command,'artifact_sha256':'1'*64,'qualified':True}
        failed=deepcopy(item);failed['qualified']=False;failed['run'].update(exit_status=-9,timed_out=True,stdout='')
        other=deepcopy(item);other['profile']='release'
        self.result={'language':'python','variant':'reference','qualified':False,'runtime_timeout_seconds':6,
                     'cases_per_profile':3,'profiles':[failed,other]}
        path=self.base/'s1-p21-task-python-reference/result.json';path.parent.mkdir()
        q.write_json(path,self.result)
        self.report={'qualified':False,'infrastructure_unchanged':True,'reports':[{'path':str(path.relative_to(self.base)),
                     'sha256':q.digest(path),'qualified':False,'cases':3}],'reference_cases':0,'mutation_profiles_rejected':0}

    def changed(self,change):
        result=deepcopy(self.result);change(result)
        path=self.base/self.report['reports'][0]['path'];q.write_json(path,result)
        report=deepcopy(self.report);report['reports'][0]['sha256']=q.digest(path)
        return report

    def test_exact_timeout_is_recoverable_not_passed(self):
        rows=recovery.failed_rows(self.base,self.report)
        self.assertEqual(len(rows),1)
        self.assertFalse(q.profile_passes(rows[0][1]['profiles'][0],'python','reference',3))

    def test_semantic_failure_rejected(self):
        report=self.changed(lambda r:r['profiles'][0]['run'].update(timed_out=False,exit_status=1,stderr='RuntimeError\n'))
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_failed_native_build_not_recovered(self):
        report=self.changed(lambda r:r.update(language='cpp'))
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_mutant_timeout_not_recovered(self):
        report=self.changed(lambda r:r.update(variant='mutant'))
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_changed_limit_rejected(self):
        report=self.changed(lambda r:r.update(runtime_timeout_seconds=30))
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_truncated_output_not_recovered(self):
        report=self.changed(lambda r:r['profiles'][0]['run'].update(output_truncated=True))
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_unexplained_stderr_not_recovered(self):
        report=self.changed(lambda r:r['profiles'][0]['run'].update(stderr='unexplained failure'))
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_missing_command_not_recovered(self):
        report=self.changed(lambda r:r['profiles'][0]['run'].update(argv=[]))
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_fake_failed_flag_on_passing_profile_rejected(self):
        report=self.changed(lambda r:r['profiles'][0].update(run=deepcopy(r['profiles'][1]['run'])))
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_inconsistent_counts_rejected(self):
        report=deepcopy(self.report);report['reference_cases']=6
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_modified_original_record_rejected(self):
        path=self.base/self.report['reports'][0]['path'];path.write_text('{}')
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,self.report)

    def test_source_drift_batch_not_recovered(self):
        report=deepcopy(self.report);report['infrastructure_unchanged']=False
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_already_passed_batch_not_recovered(self):
        report=deepcopy(self.report);report['qualified']=True
        with self.assertRaises(ValueError): recovery.failed_rows(self.base,report)

    def test_initial_failure_metadata_is_not_rewritten(self):
        before=(self.base/self.report['reports'][0]['path']).read_bytes()
        original=deepcopy(self.report)
        recovery.failed_rows(self.base,self.report)
        self.assertEqual(self.report,original)
        self.assertEqual((self.base/self.report['reports'][0]['path']).read_bytes(),before)

    def test_parent_escape_rejected_before_reading(self):
        report=deepcopy(self.report);report['reports'][0]['path']='../outside/result.json'
        with self.assertRaisesRegex(ValueError,'unsafe'): recovery.failed_rows(self.base,report)

    def index_fixture(self, recovered=False):
        study=json.loads(q.STUDY.read_text());tasks=[t['id'] for t in study['tasks']]
        reports=[];rows=[];paths=[]
        for family,subset in (('numeric',tasks[:4]),('arrays',tasks[4:8]),('remaining',tasks[8:])):
            path=Path(self.tmp.name)/family;path.mkdir();paths.append(path)
            report={'fixture_family':family,'fixture_seeds':study['fixture_seeds'],'public_smoke':False,
                    'tasks':subset,'reference_cases':100,'mutation_profiles_rejected':30*len(subset)}
            if recovered and family=='remaining':
                report['recovery']={'base_path':'build/synthetic-original'}
                q.write_json(path/'recovery.json',{'synthetic_unit_test':True})
            q.write_json(path/'qualification.json',report);reports.append(report)
            row={'path':str(path.relative_to(q.ROOT)),'sha256':q.digest(path/'qualification.json')}
            if recovered and family=='remaining': row['recovery_sha256']=q.digest(path/'recovery.json')
            rows.append(row)
        index={'version':1,'kind':'local_fixture_index','provider_calls':0,'independent_review':'pending',
               'paid_execution_ready':False,'external_gate_passed':False,'study_sha256':q.digest(q.STUDY),
               'tasks':tasks,'reports':rows,'reference_cases':300,'mutation_profiles_rejected':720}
        return index,reports,paths

    def test_index_creation_validates_every_report_once(self):
        expected,reports,paths=self.index_fixture()
        with patch.object(q,'validate_report',side_effect=reports) as checked:
            self.assertEqual(coverage.create(paths,self.base),expected)
            self.assertEqual(checked.call_count,3)

    def test_index_accepts_validated_historical_numeric_family_default(self):
        index,reports,paths=self.index_fixture()
        del reports[0]['fixture_family']
        q.write_json(paths[0]/'qualification.json',reports[0])
        index['reports'][0]['sha256']=q.digest(paths[0]/'qualification.json')
        with patch.object(q,'validate_report',side_effect=reports):
            self.assertEqual(coverage.validate(index,self.base)['tasks'],24)

    def test_index_cli_creation_does_not_repeat_validation(self):
        expected,reports,paths=self.index_fixture();output=Path(self.tmp.name)/'index.json'
        argv=['pilot_fixture_index.py','--compiler',str(self.base),'--index',str(output)]
        for path in paths: argv+=['--report',str(path)]
        with patch.object(sys,'argv',argv),patch.object(q,'validate_report',side_effect=reports) as checked,redirect_stdout(io.StringIO()):
            self.assertEqual(coverage.main(),0)
            self.assertEqual(checked.call_count,3)
        self.assertEqual(json.loads(output.read_text()),expected)

    def test_recovered_index_uses_full_lineage_validator_once(self):
        index,reports,paths=self.index_fixture(True)
        with patch.object(q,'validate_report',side_effect=reports[:2]) as checked,patch.object(recovery,'validate',return_value=reports[2]) as lineage:
            self.assertEqual(coverage.validate(index,self.base)['tasks'],24)
            self.assertEqual(checked.call_count,2)
            lineage.assert_called_once_with(paths[2],self.base)

    def test_recovered_index_requires_manifest_binding(self):
        index,reports,paths=self.index_fixture(True)
        del index['reports'][2]['recovery_sha256']
        with patch.object(q,'validate_report',side_effect=reports):
            with self.assertRaisesRegex(ValueError,'explicitly bound'): coverage.validate(index,self.base)

    def test_recovered_index_rejects_changed_report_hash(self):
        index,reports,paths=self.index_fixture(True);index['reports'][2]['sha256']='0'*64
        with patch.object(q,'validate_report',side_effect=reports[:2]),patch.object(recovery,'validate',return_value=reports[2]):
            with self.assertRaisesRegex(ValueError,'report hash mismatch'): coverage.validate(index,self.base)


if __name__=='__main__':
    result=unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(RecoveryTests))
    if result.wasSuccessful(): print(f'L001_CASES={result.testsRun}')
    sys.exit(0 if result.wasSuccessful() else 1)
