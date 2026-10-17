#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Counted offline p09-p24 acceptance and fail-closed qualification tests."""
from copy import deepcopy
import json
from pathlib import Path
import sys
import unittest
from agent_numeric import FixtureEvidenceTests, qualification
import pilot_remaining as fixtures
import pilot_fixture_index as coverage
import pilot_study as study_status
from agent_recovery import RecoveryTests
from unittest.mock import patch


class RemainingTests(FixtureEvidenceTests):
    family="remaining"
    fixtures=fixtures
    algorithm_file="search.l001"
    minimum_hidden_cases=10
    fault_profiles=0
    literal_cases=0

    def test_equal_range_exact_half_open_occurrences(self):
        for a,b,expected in fixtures.cases(fixtures.TASKS[0],104729):
            lo,hi=expected
            self.assertTrue(all(x<b for x in a[:lo]))
            self.assertTrue(all(x==b for x in a[lo:hi]))
            self.assertTrue(all(x>b for x in a[hi:]))

    def test_merge_multiset_and_order(self):
        from collections import Counter
        for a,b,expected in fixtures.cases(fixtures.TASKS[1],104729):
            self.assertEqual(Counter(expected),Counter(a+b))
            self.assertEqual(expected,sorted(expected))

    def test_argsort_stable_permutation(self):
        for a,b,expected in fixtures.cases(fixtures.TASKS[2],104729):
            self.assertEqual(sorted(expected),list(range(len(a))))
            self.assertEqual([(a[i],i) for i in expected],sorted((value,i) for i,value in enumerate(a)))

    def test_nearest_arbitrary_precision_extremes(self):
        self.assertEqual(fixtures.oracle(fixtures.TASKS[3],(fixtures.MIN,fixtures.MAX),0),1)
        self.assertEqual(fixtures.oracle(fixtures.TASKS[3],(-2,2),0),0)

    def test_filesystem_linux_errors_and_preservation(self):
        self.assertEqual(fixtures.oracle(fixtures.TASKS[4],(b'first',None,'normal'),None),(2,None,b'sentinel'))
        self.assertEqual(fixtures.oracle(fixtures.TASKS[6],(b'\xff',b'valid','normal'),None),(84,None))
        self.assertEqual(fixtures.oracle(fixtures.TASKS[5],(bytes(range(256)),None,'normal'),None),(0,128))
        self.assertEqual(fixtures.oracle(fixtures.TASKS[7],(b'\0\xff\x01',None,'normal'),None),(0,2,b'\xff\x01'))
        self.assertEqual(fixtures.oracle(fixtures.TASKS[5],(None,None,'nul'),None),(22,None))
        self.assertEqual(fixtures.oracle(fixtures.TASKS[4],(b'a',b'b','destination_nul'),None),(22,None,b'sentinel'))

    def test_refactoring_errors_and_actual_payload(self):
        self.assertEqual(fixtures.oracle(fixtures.TASKS[8],2**40,None),(0,2**40))
        self.assertEqual(fixtures.oracle(fixtures.TASKS[9],(1,2,3),2),(2,3))
        self.assertEqual(fixtures.oracle(fixtures.TASKS[10],(1,2),2),(1,None,[1,2]))

    def test_transactional_pop_preserves_error_input(self):
        self.assertEqual(fixtures.oracle(fixtures.TASKS[13],(1,2),3),(1,None,[1,2]))
        self.assertEqual(fixtures.oracle(fixtures.TASKS[13],(1,2,3),2),(0,[3,2],[1]))

    def test_particle_closed_form_matches_step_oracle(self):
        for a,b,expected in fixtures.cases(fixtures.TASKS[14],104729):
            current=list(a)
            for _ in range(b):
                current=[(p+(-v if not 0<=p+v<=100 else v),-v if not 0<=p+v<=100 else v) for p,v in current]
            self.assertEqual(current,expected)

    def test_diffusion_truncates_negative_average(self):
        self.assertEqual(fixtures.oracle(fixtures.TASKS[15],(-2,1),1),[0,0])
        self.assertEqual(fixtures.oracle(fixtures.TASKS[15],(0,9,-3),1),[4,2,3])

    def test_simulation_domains_bounded(self):
        for task,a,b in ((fixtures.TASKS[14],((101,1),),1),(fixtures.TASKS[14],(),251),(fixtures.TASKS[15],(1001,),0),(fixtures.TASKS[15],(),21)):
            with self.assertRaises(ValueError): fixtures.oracle(task,a,b)

    def static_profile(self):
        row=next(r for r in self.report['reports'] if 'p20-validated-owned-copy-l001-mutant/' in r['path'])
        result=json.loads((self.output/row['path']).read_text())
        return result['profiles'][0],result['diagnostic_expectation'],(self.output/row['path']).parent/'project'

    def test_source_rejection_has_code_span_and_no_execution(self):
        item,contract,project=self.static_profile()
        self.assertTrue(qualification.diagnostic_passes(item,contract,project))
        self.assertIsNone(item['run'])
        self.assertIsNone(item['build'])

    def test_unrelated_diagnostic_cannot_qualify(self):
        item,contract,project=self.static_profile()
        data=json.loads(item['diagnostic']['stdout'])
        for field,value in (('code','L001-SYN-002'),('category','toolchain'),('message','missing tool')):
            changed=deepcopy(item); payload=deepcopy(data);payload['diagnostics'][0][field]=value
            changed['diagnostic']['stdout']=json.dumps(payload)
            self.assertFalse(qualification.diagnostic_passes(changed,contract,project))

    def test_empty_or_invalid_span_cannot_qualify(self):
        item,contract,project=self.static_profile()
        data=json.loads(item['diagnostic']['stdout'])
        for start,end in ((0,0),(-1,3),(0,999999)):
            changed=deepcopy(item);payload=deepcopy(data);payload['diagnostics'][0]['span'].update(start=start,end=end)
            changed['diagnostic']['stdout']=json.dumps(payload)
            self.assertFalse(qualification.diagnostic_passes(changed,contract,project))

    def test_static_timeout_and_missing_tool_rejected(self):
        item,contract,project=self.static_profile()
        for field,value in (('timed_out',True),('exit_status',127),('output_truncated',True)):
            changed=deepcopy(item);changed['diagnostic'][field]=value
            self.assertFalse(qualification.diagnostic_passes(changed,contract,project))

    def test_changed_assets_metadata_rejected(self):
        report=deepcopy(self.report)
        row=next(r for r in report['reports'] if 'p13-copy-two-text-files-l001-reference/' in r['path'])
        path=self.output/row['path'];result=json.loads(path.read_text());result['asset_hashes']={}
        encoded=json.dumps(result).encode();row['sha256']=qualification.hashlib.sha256(encoded).hexdigest()
        self.corrupt([(path,encoded),(self.output/'qualification.json',json.dumps(report).encode())])

    def test_missing_asset_snapshot_rejected(self):
        row=next(r for r in self.report['reports'] if 'p13-copy-two-text-files-l001-reference/' in r['path'])
        path=(self.output/row['path']).parent/'fixture-inputs/data/c0/first'
        saved=path.with_suffix('.saved');path.rename(saved)
        try:
            with self.assertRaises(ValueError): qualification.validate_report(self.output,self.compiler)
        finally: saved.rename(path)

    def test_forged_runtime_bound_rejected(self):
        self.first_result_change(lambda r:r.__setitem__('runtime_timeout_seconds',900))

    def test_index_rejects_partial_real_seed_report(self):
        study=json.loads(qualification.STUDY.read_text())
        index={'version':1,'kind':'local_fixture_index','provider_calls':0,'independent_review':'pending',
               'paid_execution_ready':False,'external_gate_passed':False,'study_sha256':qualification.digest(qualification.STUDY),
               'tasks':[t['id'] for t in study['tasks']], 'reports':[{'path':str(self.output.relative_to(qualification.ROOT)),
               'sha256':qualification.digest(self.output/'qualification.json')}]}
        with self.assertRaisesRegex(ValueError,'partial seed'): coverage.validate(index,self.compiler)

    def test_index_fail_closed_scope_and_counts(self):
        # Unit-test aggregation separately; these mocked reports are never written
        # or described as qualification evidence.
        study=json.loads(qualification.STUDY.read_text())
        tasks=[t['id'] for t in study['tasks']]
        reports=[{'fixture_family':family,'fixture_seeds':study['fixture_seeds'],'public_smoke':False,
                  'tasks':subset,'reference_cases':100,'mutation_profiles_rejected':30*len(subset)}
                 for family,subset in (('numeric',tasks[:4]),('arrays',tasks[4:8]),('remaining',tasks[8:]))]
        index={'version':1,'kind':'local_fixture_index','provider_calls':0,'independent_review':'pending',
               'paid_execution_ready':False,'external_gate_passed':False,'study_sha256':qualification.digest(qualification.STUDY),
               'tasks':tasks,'reports':[{'path':f'build/unit{i}','sha256':'0'*64} for i in range(3)],
               'reference_cases':300,'mutation_profiles_rejected':720}
        with patch.object(qualification,'validate_report',side_effect=reports):
            self.assertEqual(coverage.validate(index,self.compiler)['tasks'],24)
        for field,value in (('reference_cases',301),('mutation_profiles_rejected',719),('paid_execution_ready',True),('independent_review','approved')):
            changed=deepcopy(index);changed[field]=value
            with patch.object(qualification,'validate_report',side_effect=reports):
                with self.assertRaises(ValueError): coverage.validate(changed,self.compiler)
        for task_list in (tasks[8:-1],tasks[7:]):
            changed=deepcopy(reports);changed[2]['tasks']=task_list
            with patch.object(qualification,'validate_report',side_effect=changed):
                with self.assertRaises(ValueError): coverage.validate(index,self.compiler)

    def test_qualified_status_never_approves_provider_work(self):
        path=Path(self.tmp.name)/'status-unit.json'
        path.write_text(json.dumps({'study_sha256':qualification.digest(qualification.STUDY)}))
        with patch.object(coverage,'validate',return_value={'tasks':24,'provider_calls':0,'independent_review':'pending'}):
            value=study_status.qualified_readiness(study_status.load(),path,self.compiler)
        self.assertFalse(value['ready_for_paid_execution'])
        self.assertEqual(value['provider_work'],'unrun')
        self.assertEqual(value['review_status'],'pending')
        self.assertEqual(len(value['draft_pending_fixture_tasks']),24)
        self.assertEqual(value['pending_fixture_tasks'],[])
        self.assertEqual(len(value['blockers']),3)

    def test_qualified_status_rejects_unbound_index(self):
        path=Path(self.tmp.name)/'invalid-status-unit.json';path.write_text('{"study_sha256":"wrong"}')
        with self.assertRaises(ValueError): study_status.qualified_readiness(study_status.load(),path,self.compiler)

    def check_python_fault(self,task,change,label):
        original=fixtures.sources
        def faulty(language,requested,variant):
            sources=original(language,requested,variant)
            path='src/api/'+fixtures.MODULES[fixtures.ordinal(requested)]+'.py'
            sources[path]=change(sources[path])
            return sources
        with patch.object(fixtures,'sources',side_effect=faulty):
            result=qualification.check(Path(self.tmp.name)/label,'python',task,104729,'reference',self.compiler,True,'remaining')
        self.assertFalse(result['qualified'])
        for item in result['profiles']:
            self.assertTrue(qualification.profile_passes(item,'python','mutant',3))
        type(self).fault_profiles+=2

    def test_injected_forwarding_fault_is_detected(self):
        self.check_python_fault(fixtures.TASKS[8],lambda source:source.replace('return submit(value)','return submit(0 if value > 0 else value)'), 'wrong-forward')

    def test_injected_repeated_error_payload_fault_is_detected(self):
        def change(source):
            return '_calls={}\n'+source.replace('if value<0: return (1,index)',
                'if value<0:\n            key=tuple(values); seen=_calls.get(key,0); _calls[key]=seen+1\n            return (1,index+1 if seen else index)')
        self.check_python_fault(fixtures.TASKS[11],change,'wrong-repeat-error')

    def test_control_unicode_quote_and_backslash_roundtrip(self):
        original=fixtures.cases
        task=fixtures.TASKS[12]
        controls=''.join(chr(i) for i in range(32))+chr(127)+'"\\\u03bb'
        def controlled(requested,seed,public=False):
            data=original(requested,seed,public)
            if requested==task:
                a=(controls,'\0\u00e9','\\"')
                data[2]=(a,None,fixtures.oracle(task,a,None))
            return data
        for language in qualification.LANGUAGES:
            with patch.object(fixtures,'cases',side_effect=controlled):
                result=qualification.check(Path(self.tmp.name)/('literal-roundtrip-'+language),language,task,104729,'reference',self.compiler,True,'remaining')
            self.assertTrue(result['qualified'],result)
            type(self).literal_cases+=2*result['cases_per_profile']


if __name__=='__main__':
    suite=unittest.TestSuite([unittest.defaultTestLoader.loadTestsFromTestCase(RemainingTests),
                             unittest.defaultTestLoader.loadTestsFromTestCase(RecoveryTests)])
    result=unittest.TextTestRunner(verbosity=2).run(suite)
    if result.wasSuccessful():
        print(f"L001_CASES={result.testsRun+RemainingTests.report['reference_cases']+RemainingTests.report['mutation_profiles_rejected']+RemainingTests.fault_profiles+RemainingTests.literal_cases}")
    sys.exit(0 if result.wasSuccessful() else 1)
