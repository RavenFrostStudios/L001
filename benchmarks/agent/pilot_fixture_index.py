#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
"""Validate exact, nonoverlapping local coverage of the frozen 24-task draft."""
import argparse
import json
from pathlib import Path
import sys
import pilot_qualify as qualification


def validate(index, compiler):
    if (index.get('version') != 1 or index.get('kind') != 'local_fixture_index'
            or index.get('provider_calls') != 0 or index.get('independent_review') != 'pending'
            or index.get('paid_execution_ready') is not False or index.get('external_gate_passed') is not False):
        raise ValueError('local index cannot claim provider evidence or review')
    study=json.loads(qualification.STUDY.read_text())
    if index.get('study_sha256') != qualification.digest(qualification.STUDY):
        raise ValueError('study drift')
    tasks=[]; cases=mutations=0; families=[]
    for row in index.get('reports',[]):
        path=qualification.ROOT/row['path']
        if not path.is_relative_to(qualification.ROOT/'build') or '..' in Path(row['path']).parts:
            raise ValueError('invalid report path')
        if 'recovery_sha256' in row:
            import pilot_fixture_recovery
            if row.get('recovery_sha256')!=qualification.digest(path/'recovery.json'):
                raise ValueError('recovery manifest must be explicitly bound')
            report=pilot_fixture_recovery.validate(path,compiler)
            if qualification.digest(path/'qualification.json')!=row['sha256']:
                raise ValueError('recovered report hash mismatch')
        else:
            report=qualification.validate_report(path,compiler,row['sha256'])
            if report.get('recovery') is not None:
                raise ValueError('recovery manifest must be explicitly bound')
        if report['public_smoke'] or report['fixture_seeds'] != study['fixture_seeds']:
            raise ValueError('partial seed coverage or public-only evidence')
        tasks+=report['tasks'];families.append(report.get('fixture_family','numeric'))
        cases+=report['reference_cases'];mutations+=report['mutation_profiles_rejected']
    if len(tasks)!=24 or len(set(tasks))!=24 or set(tasks)!={t['id'] for t in study['tasks']}:
        raise ValueError('missing, overlapping or unexpected task qualification')
    if len(set(families))!=len(families) or index.get('tasks')!=[t['id'] for t in study['tasks']]:
        raise ValueError('duplicate family or incorrect task order')
    if index.get('reference_cases')!=cases or index.get('mutation_profiles_rejected')!=mutations or mutations!=720 or cases<=0:
        raise ValueError('incorrect aggregate counts')
    return {'tasks':24,'reference_cases':cases,'mutation_profiles_rejected':mutations,'provider_calls':0,'independent_review':'pending'}


def create(paths, compiler):
    rows=[];cases=mutations=0
    for path in paths:
        path=path.resolve()
        digest=qualification.digest(path/'qualification.json')
        report=json.loads((path/'qualification.json').read_text())
        row={'path':str(path.relative_to(qualification.ROOT)),'sha256':digest}
        if report.get('recovery') is not None:
            row['recovery_sha256']=qualification.digest(path/'recovery.json')
        rows.append(row)
        cases+=report['reference_cases'];mutations+=report['mutation_profiles_rejected']
    study=json.loads(qualification.STUDY.read_text())
    index={'version':1,'kind':'local_fixture_index','study_sha256':qualification.digest(qualification.STUDY),
           'provider_calls':0,'independent_review':'pending','paid_execution_ready':False,'external_gate_passed':False,
           'tasks':[t['id'] for t in study['tasks']],'reports':rows,'reference_cases':cases,'mutation_profiles_rejected':mutations}
    validate(index,compiler)
    return index


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler',type=Path,required=True)
    parser.add_argument('--index',type=Path,required=True)
    parser.add_argument('--report',type=Path,action='append')
    args=parser.parse_args()
    try:
        if args.report:
            if args.index.exists() or not args.index.resolve().is_relative_to(qualification.ROOT/'build'):
                raise ValueError('index must be new and local below build/')
            index=create(args.report,args.compiler)
            args.index.parent.mkdir(parents=True,exist_ok=True)
            qualification.write_json(args.index,index)
            result={k:index[k] for k in ('reference_cases','mutation_profiles_rejected','provider_calls','independent_review')}
            result['tasks']=len(index['tasks'])
        else:
            index=json.loads(args.index.read_text())
            result=validate(index,args.compiler)
        print(json.dumps(result))
        return 0
    except (OSError,ValueError,KeyError) as error:
        print(str(error),file=sys.stderr);return 1


if __name__=='__main__': sys.exit(main())
