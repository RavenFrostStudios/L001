#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Retain a failed qualification and replay only identical timed-out fixtures.

This is local infrastructure recovery, not model retry selection. No provider
transport, source repair, limit increase, or mutation of original evidence.
"""
import argparse
from copy import deepcopy
import json
from pathlib import Path
import re
import shutil
import sys
import pilot_qualify as q


def failed_rows(base, report):
    if report.get('qualified') is not False or report.get('infrastructure_unchanged') is not True:
        raise ValueError('only an intact failed batch can be recovered')
    failed=[]
    for row in report['reports']:
        if not re.fullmatch(r's[0-9]+-p[0-9]{2}-[a-z0-9-]+-(l001|python|cpp)-(reference|mutant)/result\.json',row.get('path','')):
            raise ValueError('unsafe original record path')
        path=base/row['path']
        if q.digest(path)!=row['sha256']: raise ValueError('original record changed')
        result=json.loads(path.read_text())
        if row['qualified'] is True: continue
        if (result['language']!='python' or result['variant']!='reference' or result['qualified'] is not False
                or result.get('runtime_timeout_seconds')!=6):
            raise ValueError('recovery is limited to six-second Python reference infrastructure timeouts')
        failures=0
        for item in result['profiles']:
            passed=q.profile_passes(item,'python','reference',result['cases_per_profile'])
            if passed:
                if item['qualified'] is not True: raise ValueError('inconsistent profile status')
                continue
            run=item.get('run')
            if (item['qualified'] is not False or item['build'] is not None or not isinstance(run,dict)
                    or run.get('timed_out') is not True or run.get('exit_status')!=-9
                    or run.get('output_truncated') is not False or run.get('stdout') or run.get('stderr')
                    or not run.get('argv') or not item.get('artifact_sha256')):
                raise ValueError('a semantic/build failure cannot be reclassified as infrastructure')
            failures+=1
        if not failures: raise ValueError('failed record has no infrastructure timeout')
        failed.append((row,result))
    if not failed: raise ValueError('no failed records to recover')
    expected_cases=sum(2*r['cases'] for r in report['reports'] if '-reference/' in r['path'] and r['qualified'])
    expected_mutations=2*sum(r['qualified'] for r in report['reports'] if '-mutant/' in r['path'])
    if report['reference_cases']!=expected_cases or report['mutation_profiles_rejected']!=expected_mutations:
        raise ValueError('original aggregate counts inconsistent')
    return failed


def validate(output, compiler):
    manifest=json.loads((output/'recovery.json').read_text())
    report=q.validate_report(output,compiler,manifest['effective_report_sha256'])
    base=q.ROOT/manifest['base_path']
    if not base.is_relative_to(q.ROOT/'build') or '..' in Path(manifest['base_path']).parts:
        raise ValueError('invalid base evidence path')
    original_path=base/'qualification.json'
    if (q.digest(original_path)!=manifest['base_report_sha256']
            or (output/'original-qualification.json').read_bytes()!=original_path.read_bytes()):
        raise ValueError('original failed evidence missing or changed')
    original=json.loads(original_path.read_text()); failures=failed_rows(base,original)
    if (manifest.get('version')!=1 or manifest.get('kind')!='local_fixture_infrastructure_recovery'
            or manifest.get('provider_calls')!=0 or manifest.get('independent_review')!='pending'
            or manifest.get('limits_changed') is not False or manifest.get('sources_changed') is not False
            or manifest.get('script_sha256')!=q.digest(output/'recovery-script.py')
            or manifest.get('replay_count')!=len(failures)):
        raise ValueError('invalid recovery metadata')
    old={r['path']:r for r in original['reports']};new={r['path']:r for r in report['reports']}
    changed={r['path'] for r,result in failures}
    if set(old)!=set(new) or set(manifest['replayed_paths'])!=changed or len(manifest['replayed_paths'])!=len(changed):
        raise ValueError('recovery omitted or added records')
    for path,row in old.items():
        if path not in changed:
            if new[path]!=row or (output/path).read_bytes()!=(base/path).read_bytes():
                raise ValueError('an unrelated original record was changed')
            continue
        before=json.loads((base/path).read_text());after=json.loads((output/path).read_text())
        for field in ('language','task','seed','variant','public_smoke','fixture_family','cases_per_profile',
                      'source_hashes','driver_sha256','asset_hashes','diagnostic_expectation','runtime_timeout_seconds'):
            if before.get(field)!=after.get(field): raise ValueError('replay changed dimensions, source or limits')
        if (output/'original-failures'/path).read_bytes()!=(base/path).read_bytes():
            raise ValueError('original failed attempt not retained')
    for field in ('study_sha256','fixture_seeds','public_smoke','fixture_family','tasks','remaining_task_count',
                  'host','versions','compiler_sha256','sandbox_probe','infrastructure_hashes','infrastructure_unchanged'):
        if report[field]!=original[field]: raise ValueError('recovery changed frozen batch context')
    if report.get('recovery')!={'base_path':manifest['base_path'],'base_report_sha256':manifest['base_report_sha256']}:
        raise ValueError('effective report lacks its failure lineage')
    return report


def recover(base, output, compiler):
    if base.is_symlink(): raise ValueError('original evidence symlink')
    base=base.resolve()
    if not base.is_relative_to(q.ROOT/'build'): raise ValueError('base evidence must remain local below build/')
    if any(path.is_symlink() for path in base.rglob('*')): raise ValueError('original evidence contains symlink')
    original=json.loads((base/'qualification.json').read_text())
    failures=failed_rows(base,original)
    if q.digest(compiler)!=original['compiler_sha256']: raise ValueError('compiler changed')
    output=q.new_output(output);excluded={Path(row['path']).parts[0] for row,result in failures}
    for path in base.iterdir():
        if path.name=='qualification.json' or path.name in excluded: continue
        if path.is_symlink(): raise ValueError('original evidence symlink')
        if path.is_dir(): shutil.copytree(path,output/path.name)
        else: shutil.copy2(path,output/path.name)
    shutil.copy2(base/'qualification.json',output/'original-qualification.json')
    shutil.copy2(Path(__file__),output/'recovery-script.py')
    report=deepcopy(original)
    for row,result in failures:
        saved=output/'original-failures'/row['path'];saved.parent.mkdir(parents=True,exist_ok=True)
        shutil.copy2(base/row['path'],saved)
        replay=q.check(output/Path(row['path']).parent,result['language'],result['task'],result['seed'],
                       result['variant'],compiler,result['public_smoke'],result['fixture_family'])
        if not replay['qualified']: raise ValueError('identical replay failed; original evidence remains failed')
        replacement=next(r for r in report['reports'] if r['path']==row['path'])
        replacement.update(sha256=q.digest(output/row['path']),qualified=True)
    report['qualified']=True
    report['reference_cases']=sum(2*r['cases'] for r in report['reports'] if '-reference/' in r['path'])
    report['mutation_profiles_rejected']=2*sum('-mutant/' in r['path'] for r in report['reports'])
    lineage={'base_path':str(base.relative_to(q.ROOT)),'base_report_sha256':q.digest(base/'qualification.json')}
    report['recovery']=lineage
    q.write_json(output/'qualification.json',report)
    manifest={'version':1,'kind':'local_fixture_infrastructure_recovery',**lineage,
              'effective_report_sha256':q.digest(output/'qualification.json'),'script_sha256':q.digest(output/'recovery-script.py'),
              'replay_count':len(failures),'replayed_paths':[r['path'] for r,result in failures],
              'provider_calls':0,'independent_review':'pending','limits_changed':False,'sources_changed':False}
    q.write_json(output/'recovery.json',manifest)
    validate(output,compiler)
    return manifest


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--base',type=Path)
    args=parser.parse_args()
    try:
        if args.base: result=recover(args.base,args.output,args.compiler)
        else: result=validate(args.output,args.compiler)
        print(json.dumps({k:result[k] for k in ('provider_calls','independent_review')}))
        return 0
    except (OSError,ValueError,KeyError) as error:
        print('fixture recovery failed: '+str(error),file=sys.stderr);return 1


if __name__=='__main__': sys.exit(main())
