#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline, isolated fixture qualification. No provider transport or credentials."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import sys

import comparison_io as isolated
import pilot_numeric as numeric

ROOT = Path(__file__).resolve().parents[2]
STUDY = ROOT / "benchmarks/agent/pilot-study.json"
LANGUAGES = ("l001", "python", "cpp")
PROFILES = ("debug", "release")


def fixture_module(family):
    if family == "numeric":
        return numeric
    if family == "arrays":
        import pilot_arrays
        return pilot_arrays
    if family == "remaining":
        import pilot_remaining
        return pilot_remaining
    raise ValueError("unsupported fixture family")


def infrastructure_paths(family="numeric"):
    paths = (Path(__file__), Path(numeric.__file__), Path(isolated.__file__),
             ROOT / "benchmarks/agent/comparison_tasks.py", ROOT / "benchmarks/agent/gemini_adapter.py", STUDY)
    return paths + ((Path(fixture_module(family).__file__),) if family != "numeric" else ())


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2, ensure_ascii=True) + "\n")


def clean_command(result):
    return (isinstance(result, dict) and type(result.get("exit_status")) is int
            and result.get("timed_out") is False and result.get("output_truncated") is False
            and isinstance(result.get("stdout"), str) and isinstance(result.get("stderr"), str)
            and isinstance(result.get("argv"), list) and bool(result["argv"]))


def profile_passes(item, language, variant, count):
    if type(count) is not int or count <= 0:
        return False
    built, ran = item.get("build"), item.get("run")
    if language != "python" and (not clean_command(built) or built["exit_status"] != 0):
        return False
    if not clean_command(ran) or not re.fullmatch(r"[0-9a-f]{64}", item.get("artifact_sha256") or ""):
        return False
    if variant == "reference":
        return ran["exit_status"] == 0 and ran["stdout"] == f"{count}\n" and not ran["stderr"]
    if variant != "mutant":
        return False
    # Only explicit assertion failures or known L001 traps qualify, not crashes/timeouts.
    assertion = (ran["exit_status"] == 1 and not ran["stdout"]
                 and ran["stderr"] in (("", "RuntimeError\n", "ZeroDivisionError\n")
                                        if language == "python" else ("",)))
    trap = (language == "l001" and ran["exit_status"] == 101 and not ran["stdout"]
            and re.fullmatch(r"L001 runtime trap at source line [1-9][0-9]*\n", ran["stderr"]))
    return bool(assertion or trap)


def diagnostic_passes(item, expectation, project):
    result = item.get("diagnostic")
    if (not clean_command(result) or result["exit_status"] != 1 or result["stderr"]
            or item.get("build") is not None or item.get("run") is not None):
        return False
    try:
        data = json.loads(result["stdout"])
        diagnostics = data["diagnostics"]
        if data["status"] != 1 or len(diagnostics) != 1:
            return False
        error = diagnostics[0]
        path = "src/api/" + expectation["module"] + ".l001"
        source = project / path
        span = error["span"]
        return (error["category"] == "source" and error["severity"] == "error"
                and error["code"] == expectation["code"]
                and error["file"] == "/work/" + path
                and expectation["fragment"] in error["message"]
                and type(span["start"]) is int and type(span["end"]) is int
                and 0 <= span["start"] < span["end"] <= len(source.read_bytes())
                and item.get("artifact_sha256") == digest(source))
    except (KeyError, TypeError, ValueError, OSError):
        return False


def fixture_assets(fixtures, task, seed, public):
    return fixtures.assets(task, seed, public) if hasattr(fixtures, "assets") else {}


def prepare_assets(project, assets):
    for name, content in assets.items():
        path = project / name
        if not name.startswith("data/") or ".." in Path(name).parts or path.is_symlink():
            raise ValueError("unsafe fixture asset")
        path.parent.mkdir(parents=True, exist_ok=True)
        if content is None:
            path.mkdir(exist_ok=True)
        else:
            path.write_bytes(content)


def asset_hashes(assets):
    return {name: hashlib.sha256(value).hexdigest() if value is not None else "directory"
            for name, value in assets.items()}


def new_output(output):
    output = Path(os.path.abspath(output))
    if not output.is_relative_to(ROOT / "build") or output == ROOT / "build":
        raise ValueError("qualification output must be a fresh directory below project build/")
    if output.exists() or any(p.is_symlink() for p in (output, *output.parents)):
        raise ValueError("existing output or symlink rejected")
    output.mkdir(parents=True)
    return output


def check(output, language, task, seed, variant, compiler, public=False, family="numeric"):
    fixtures = fixture_module(family)
    if language not in LANGUAGES or task not in fixtures.TASKS or variant not in ("reference", "mutant"):
        raise ValueError("unsupported qualification input")
    if output.exists():
        raise ValueError("check output already exists")
    project = output / "project"
    project.mkdir(parents=True)
    source_hashes = {}
    for name, source in fixtures.sources(language, task, variant).items():
        path = project / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(source)
        source_hashes[name] = digest(path)
    if language == "l001":
        driver = project / "src/main.l001"
        (project / "l001.toml").write_text('[project]\nname="' + family + '_qualification"\nlanguage="0.1"\nentry="src/main.l001"\n')
    else:
        driver = project / ("driver.py" if language == "python" else "driver.cpp")
    driver.write_text(fixtures.driver(language, task, seed, public))
    count = len(fixtures.cases(task, seed, public))
    assets = fixture_assets(fixtures, task, seed, public)
    prepare_assets(output / "fixture-inputs", assets)
    runtime_timeout = 30 if assets else 6
    expectation = fixtures.diagnostic_expectation(language, task, variant) if hasattr(fixtures, "diagnostic_expectation") else None
    profiles = []
    for profile in PROFILES:
        prepare_assets(project, assets)
        artifact = project / ("accepted-" + profile)
        built = None
        if expectation is not None:
            command = ["/l001c", "check", "/work", "--diagnostics", "json"]
            if profile == "release": command.append("--release")
            item = {"profile": profile, "build": None, "run": None,
                    "diagnostic": isolated.invoke(project, command, compiler),
                    "artifact_sha256": digest(project / ("src/api/" + expectation["module"] + ".l001"))}
            item["qualified"] = diagnostic_passes(item, expectation, project)
            profiles.append(item)
            continue
        if language == "python":
            command = ["/usr/bin/python3", *(["-O"] if profile == "release" else []), "driver.py"]
        elif language == "cpp":
            built = isolated.invoke(project, ["/usr/bin/g++", "-std=c++20",
                    "-O2" if profile == "release" else "-O0", "-g", "-fno-fast-math",
                    "-ffp-contract=off", "-Isrc", "driver.cpp", "-o", artifact.name])
            command = ["/work/" + artifact.name]
        else:
            command = ["/l001c", "build", "/work", "--cc", "/usr/bin/gcc", "-o", "/work/" + artifact.name]
            if profile == "release":
                command.append("--release")
            built = isolated.invoke(project, command, compiler)
            command = ["/work/" + artifact.name]
        item = {"profile": profile, "build": built, "run": None, "artifact_sha256": None}
        target = driver if language == "python" else artifact
        if ((built is None or clean_command(built) and built["exit_status"] == 0)
                and target.is_file() and not target.is_symlink()):
            item["artifact_sha256"] = digest(target)
            item["run"] = isolated.invoke(project, command, timeout=runtime_timeout)
        item["qualified"] = profile_passes(item, language, variant, count)
        profiles.append(item)
    result = {"version": 1, "kind": "local_fixture_qualification", "language": language,
              "task": task, "seed": seed, "variant": variant, "public_smoke": public, "fixture_family": family,
              "cases_per_profile": count, "source_hashes": source_hashes,
              "driver_sha256": digest(driver), "profiles": profiles,
              "qualified": all(item["qualified"] for item in profiles),
              "provider_calls": 0, "independent_review": "pending"}
    if family == "remaining":
        result["asset_hashes"] = asset_hashes(assets)
        result["diagnostic_expectation"] = expectation
        result["runtime_timeout_seconds"] = runtime_timeout
    write_json(output / "result.json", result)
    return result


def qualify(output, compiler, seeds, public=False, family="numeric"):
    fixtures = fixture_module(family)
    compiler = Path(compiler).resolve(strict=True)
    if not compiler.is_file() or not os.access(compiler, os.X_OK):
        raise ValueError("usable L001 compiler required")
    output = new_output(output)
    study = json.loads(STUDY.read_text())
    if not seeds or len(seeds) != len(set(seeds)) or any(s not in study["fixture_seeds"] for s in seeds):
        raise ValueError("qualification seeds must be a nonempty subset of frozen study seeds")
    frozen = {str(p.relative_to(ROOT)): p.read_bytes() for p in infrastructure_paths(family)}
    compiler_hash = digest(compiler)
    for name, data in frozen.items():
        snapshot = output / "infrastructure" / name
        snapshot.parent.mkdir(parents=True, exist_ok=True)
        snapshot.write_bytes(data)
    (output / "study-snapshot.json").write_bytes(STUDY.read_bytes())
    probe = isolated.probe(output)
    versions = {}
    for tool in ("gcc", "g++", "python3"):
        result = isolated.invoke(output, ["/usr/bin/" + tool, "--version"])
        if not clean_command(result) or result["exit_status"] != 0:
            raise ValueError("required tool unavailable: " + tool)
        versions[tool] = result
    versions["l001c"] = isolated.invoke(output, ["/l001c", "version"], compiler)
    if not clean_command(versions["l001c"]) or versions["l001c"]["exit_status"] != 0:
        raise ValueError("compiler version probe failed")
    reports = []
    for seed in seeds:
        for task in fixtures.TASKS:
            for language in LANGUAGES:
                for variant in ("reference", "mutant"):
                    name = f"s{seed}-{task}-{language}-{variant}"
                    result = check(output / name, language, task, seed, variant, compiler, public, family)
                    reports.append({"path": name + "/result.json", "sha256": digest(output / name / "result.json"),
                                    "qualified": result["qualified"], "cases": result["cases_per_profile"]})
                    print(f"{name}: {'qualified' if result['qualified'] else 'FAILED'}", flush=True)
    report = {"version": 1, "kind": "local_fixture_qualification", "provider_calls": 0,
              "external_gate_passed": False, "paid_execution_ready": False,
              "independent_review": "pending", "study_sha256": digest(STUDY),
              "fixture_seeds": seeds, "public_smoke": public, "fixture_family": family,
              "tasks": list(fixtures.TASKS), "remaining_task_count": len(study["tasks"]) - len(fixtures.TASKS),
              "host": {"system": platform.system(), "release": platform.release(), "machine": platform.machine()},
              "versions": versions, "compiler_sha256": compiler_hash, "sandbox_probe": probe,
              "infrastructure_hashes": {name: hashlib.sha256(data).hexdigest() for name, data in frozen.items()},
              "infrastructure_unchanged": all((ROOT / name).read_bytes() == data for name, data in frozen.items())
                                           and digest(compiler) == compiler_hash,
              "reports": reports, "qualified": all(r["qualified"] for r in reports),
              "reference_cases": sum(2 * r["cases"] for r in reports if "-reference/" in r["path"] and r["qualified"]),
              "mutation_profiles_rejected": 2 * sum(r["qualified"] for r in reports if "-mutant/" in r["path"])}
    report["qualified"] &= report["infrastructure_unchanged"]
    write_json(output / "qualification.json", report)
    return report


def validate_report(output, compiler, expected_sha256=None):
    """Check local evidence completeness/integrity, not independent provider provenance."""
    output, compiler = Path(output), Path(compiler)
    report = json.loads((output / "qualification.json").read_text())
    if expected_sha256 is not None and (not re.fullmatch(r"[0-9a-f]{64}", expected_sha256)
                                       or expected_sha256 != digest(output / "qualification.json")):
        raise ValueError("historical report hash mismatch")
    family = report.get("fixture_family", "numeric")
    fixtures = fixture_module(family)
    study = json.loads(STUDY.read_text())
    def require(condition, message):
        if not condition:
            raise ValueError(message)
    require(report.get("version") == 1 and report.get("kind") == "local_fixture_qualification"
            and report.get("provider_calls") == 0 and report.get("external_gate_passed") is False
            and report.get("paid_execution_ready") is False and report.get("independent_review") == "pending",
            "qualification cannot claim provider evidence, review or paid readiness")
    require(report.get("study_sha256") == digest(STUDY) == digest(output / "study-snapshot.json"), "study hash mismatch")
    require(report.get("compiler_sha256") == digest(compiler), "compiler hash mismatch")
    require(report.get("tasks") == list(fixtures.TASKS) and
            report.get("remaining_task_count") == len(study["tasks"]) - len(fixtures.TASKS),
            "incorrect task scope")
    seeds = report.get("fixture_seeds")
    require(isinstance(seeds, list) and bool(seeds) and len(seeds) == len(set(seeds))
            and all(s in study["fixture_seeds"] for s in seeds), "invalid qualification seeds")
    require(type(report.get("public_smoke")) is bool, "missing fixture scope")
    infrastructure = infrastructure_paths(family)
    hashes = report.get("infrastructure_hashes", {})
    require(report.get("infrastructure_unchanged") is True and set(hashes) == {str(p.relative_to(ROOT)) for p in infrastructure},
            "incomplete infrastructure hashes")
    for source in infrastructure:
        snapshot = output / "infrastructure" / source.relative_to(ROOT)
        require(snapshot.is_file() and not snapshot.is_symlink() and digest(snapshot) == hashes[str(source.relative_to(ROOT))],
                "missing or modified infrastructure snapshot")
        # A caller-bound historical report may retain an older runner. Fixture/oracle
        # and sandbox dependencies still must match; stored Python is never executed.
        require(expected_sha256 is not None and source == Path(__file__) or digest(source) == digest(snapshot),
                "infrastructure hash mismatch")
    require(clean_command(report.get("sandbox_probe")) and report["sandbox_probe"]["exit_status"] == 0,
            "missing isolation evidence")
    for tool in ("gcc", "g++", "python3", "l001c"):
        version = report.get("versions", {}).get(tool)
        require(clean_command(version) and version["exit_status"] == 0 and version["stdout"].strip(),
                "missing tool version evidence")
    expected_paths = {f"s{seed}-{task}-{language}-{variant}/result.json": (seed, task, language, variant)
                      for seed in seeds for task in fixtures.TASKS for language in LANGUAGES
                      for variant in ("reference", "mutant")}
    rows = report.get("reports", [])
    require(len(rows) == len(expected_paths) and {r.get("path") for r in rows} == set(expected_paths),
            "missing, duplicate or unexpected qualification record")
    reference_cases = mutation_profiles = 0
    for row in rows:
        path = output / row["path"]
        require(path.is_file() and not path.is_symlink() and row["sha256"] == digest(path), "result hash mismatch")
        result = json.loads(path.read_text())
        seed, task, language, variant = expected_paths[row["path"]]
        require((result.get("seed"), result.get("task"), result.get("language"), result.get("variant"))
                == (seed, task, language, variant), "record dimensions mismatch")
        require(result.get("public_smoke") is report["public_smoke"] and result.get("provider_calls") == 0,
                "record scope mismatch")
        require(result.get("fixture_family", "numeric") == family, "fixture family mismatch")
        count = len(fixtures.cases(task, seed, report["public_smoke"]))
        require(result.get("cases_per_profile") == row.get("cases") == count and count > 0, "wrong case count")
        project = path.parent / "project"
        expected_sources = fixtures.sources(language, task, variant)
        for name, source in expected_sources.items():
            source_path = project / name
            require(source_path.is_file() and not source_path.is_symlink() and source_path.read_text() == source,
                    "source snapshot mismatch")
        require(result.get("source_hashes") == {name: digest(project / name) for name in expected_sources},
                "source hash mismatch")
        driver = project / ("src/main.l001" if language == "l001" else "driver.py" if language == "python" else "driver.cpp")
        require(driver.is_file() and not driver.is_symlink() and driver.read_text() == fixtures.driver(language, task, seed, report["public_smoke"])
                and result.get("driver_sha256") == digest(driver), "driver hash mismatch")
        profiles = result.get("profiles", [])
        expectation = fixtures.diagnostic_expectation(language, task, variant) if hasattr(fixtures, "diagnostic_expectation") else None
        if family == "remaining":
            assets = fixture_assets(fixtures, task, seed, report["public_smoke"])
            require(result.get("asset_hashes") == asset_hashes(assets),
                    "fixture asset metadata mismatch")
            for name, value in assets.items():
                snapshot = path.parent / "fixture-inputs" / name
                require(not snapshot.is_symlink() and (snapshot.is_dir() if value is None else
                        snapshot.is_file() and snapshot.read_bytes() == value), "fixture input snapshot missing or modified")
            require(result.get("diagnostic_expectation") == expectation, "diagnostic contract mismatch")
            require(result.get("runtime_timeout_seconds") == (30 if assets else 6), "runtime bound mismatch")
        require([p.get("profile") for p in profiles] == list(PROFILES), "omitted or duplicate profile")
        for item in profiles:
            if expectation is not None:
                require(diagnostic_passes(item, expectation, project) and item.get("qualified") is True,
                        "expected source diagnostic missing or unrelated failure")
                continue
            artifact = driver if language == "python" else project / ("accepted-" + item["profile"])
            require(artifact.is_file() and not artifact.is_symlink() and item.get("artifact_sha256") == digest(artifact),
                    "missing or modified executable artifact")
            require(profile_passes(item, language, variant, count) and item.get("qualified") is True,
                    "profile did not qualify")
        require(result.get("qualified") is True and row.get("qualified") is True, "unqualified record")
        if variant == "reference":
            reference_cases += 2 * count
        else:
            mutation_profiles += 2
    require(report.get("qualified") is True and report.get("reference_cases") == reference_cases
            and report.get("mutation_profiles_rejected") == mutation_profiles, "invalid aggregate counts")
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--seed", type=int, action="append", help="default: all frozen fixture seeds")
    parser.add_argument("--public-smoke", action="store_true")
    parser.add_argument("--family", choices=("numeric", "arrays", "remaining"), default="numeric")
    parser.add_argument("--expected-report-sha256", help="bind a historical report while allowing only runner-source changes")
    parser.add_argument("--verify-only", action="store_true", help="validate retained local qualification evidence without executing programs")
    args = parser.parse_args()
    try:
        if args.verify_only:
            report = validate_report(args.output, args.compiler, args.expected_report_sha256)
        else:
            if args.expected_report_sha256:
                raise ValueError("historical report binding is verification-only")
            report = qualify(args.output, args.compiler, args.seed or json.loads(STUDY.read_text())["fixture_seeds"], args.public_smoke, args.family)
            validate_report(args.output, args.compiler)
        print(json.dumps({key: report[key] for key in ("qualified", "reference_cases", "mutation_profiles_rejected", "provider_calls")}))
        return 0 if report["qualified"] else 1
    except (OSError, ValueError, RuntimeError) as error:
        print("qualification failed: " + str(error), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
