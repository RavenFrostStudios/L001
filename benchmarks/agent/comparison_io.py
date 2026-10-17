#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Strict comparison inputs and network-isolated hidden execution."""
import hashlib
import json
import os
from pathlib import Path
import resource
import shutil
import signal
import subprocess
import tempfile
import time
import comparison_tasks as tasks
import gemini_adapter as common

ROOT = tasks.ROOT


def inputs(request, key):
    common.require(request.get("comparison_version") == 1 and request.get("protocol_version") == 1,
                   "unsupported comparison protocol")
    language, task = request.get("language"), request.get("task_id")
    common.require(language in tasks.LANGUAGES and task in tasks.TASKS, "unreviewed comparison language/task")
    common.require(request.get("prompt") == tasks.prompt(language, task), "unreviewed comparison prompt")
    common.require(request.get("context_mode") in ("cold", "reused") and type(request.get("seed")) is int,
                   "invalid context or fixture seed")
    namespace = request.get("model_settings", {}).get("run_namespace")
    common.require(isinstance(namespace, str) and len(namespace) == 64 and all(c in "0123456789abcdef" for c in namespace),
                   "comparison run namespace missing")
    common.require(isinstance(request.get("session_key"), str) and len(request["session_key"]) <= 200, "invalid session")
    reference = tasks.reference(language)
    common.require(request.get("references") in ([], [reference]), "unreviewed comparison reference")
    workspace = Path(request["workspace"])
    common.require(not workspace.is_symlink() and (workspace / "src").is_dir() and
                   not (workspace / "src").is_symlink(), "unsafe comparison workspace")
    paths = sorted((workspace / "src").rglob("*"))
    common.require(not any(p.is_symlink() for p in paths), "candidate symlink rejected")
    sources = {str(p.relative_to(workspace)): p.read_text() for p in paths if p.is_file()}
    common.require(sources == tasks.sources(language, task), "unreviewed comparison starter")
    text = json.dumps({"language": language, "task": request["prompt"], "files": sources,
                       "references": request["references"]}, ensure_ascii=True)
    common.require(len(text.encode()) <= common.MAX_BYTES and key not in text and
                   not common.GOOGLE_KEY.search(text) and not common.XAI_KEY.search(text), "unsafe task content")
    return workspace, sources, {"role": "user", "parts": [{"text": text}]}


def sandbox_argv(directory, command, compiler=None):
    bwrap = shutil.which("bwrap")
    common.require(bool(bwrap), "bubblewrap missing; no host execution fallback")
    args = [bwrap, "--unshare-all", "--die-with-parent", "--new-session", "--cap-drop", "ALL",
            "--ro-bind", "/usr", "/usr", "--symlink", "usr/lib", "/lib",
            "--symlink", "usr/lib64", "/lib64", "--proc", "/proc", "--dev", "/dev",
            "--tmpfs", "/tmp", "--bind", str(Path(directory).resolve()), "/work",
            "--chdir", "/work", "--clearenv", "--setenv", "PATH", "/usr/bin",
            "--setenv", "HOME", "/tmp", "--setenv", "LC_ALL", "C.UTF-8"]
    if compiler:
        args.extend(["--ro-bind", str(Path(compiler).resolve()), "/l001c"])
    return args + ["--", *command]


def limits():
    resource.setrlimit(resource.RLIMIT_CPU, (30, 30))
    resource.setrlimit(resource.RLIMIT_AS, (2 * 1024**3, 2 * 1024**3))
    resource.setrlimit(resource.RLIMIT_FSIZE, (16 * 1024**2, 16 * 1024**2))
    resource.setrlimit(resource.RLIMIT_NOFILE, (128, 128))
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def invoke(directory, command, compiler=None, timeout=35):
    argv = sandbox_argv(directory, command, compiler)
    started = time.monotonic()
    with tempfile.TemporaryFile() as stdout, tempfile.TemporaryFile() as stderr:
        process = subprocess.Popen(argv, stdout=stdout, stderr=stderr, start_new_session=True,
                                   env={"PATH": "/usr/bin"}, preexec_fn=limits)
        timed_out = False
        try:
            process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            timed_out = True
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
        result = {"argv": argv, "exit_status": process.returncode, "timed_out": timed_out,
                  "wall_ms": round((time.monotonic() - started) * 1000), "output_truncated": False}
        for name, stream in (("stdout", stdout), ("stderr", stderr)):
            size = stream.tell()
            stream.seek(0)
            result[name] = stream.read(65536).decode("utf-8", "replace")
            result["output_truncated"] |= size > 65536
        return result


def probe(directory):
    with tempfile.TemporaryDirectory(prefix="l001-host-probe-") as private:
        marker = Path(private) / "host-only"
        marker.write_bytes(b"L001 sandbox isolation sentinel\n")
        source = ("import json,os; print(json.dumps({'net':os.readlink('/proc/self/ns/net'),"
                  "'secret_visible':os.path.exists(" + repr(str(marker)) + "),"
                  "'env':sorted(os.environ)}))")
        result = invoke(directory, ["/usr/bin/python3", "-c", source], timeout=10)
    common.require(result["exit_status"] == 0 and not result["stderr"], "isolated execution unavailable")
    value = json.loads(result["stdout"])
    common.require(value["net"] != os.readlink("/proc/self/ns/net") and not value["secret_visible"] and
                   set(value["env"]) <= {"PATH", "HOME", "LC_ALL", "LC_CTYPE", "PWD"}, "sandbox probe failed")
    return result


def check(language, task, workspace, output, compiler, seed):
    common.require(language in tasks.LANGUAGES and task in tasks.TASKS, "unknown hidden task")
    common.require(not output.exists(), "acceptance output already exists")
    expected = tasks.sources(language, task)
    paths = list((workspace / "src").rglob("*"))
    common.require(not workspace.is_symlink() and not (workspace / "src").is_symlink() and
                   not any(p.is_symlink() for p in paths), "unsafe candidate")
    actual = {str(p.relative_to(workspace)): p for p in paths if p.is_file()}
    common.require(set(actual) == set(expected) and all(p.stat().st_size <= 32768 for p in actual.values()),
                   "unexpected/missing candidate file")
    output.mkdir(parents=True)
    project = output / "project"
    (project / "src").mkdir(parents=True)
    for name, path in actual.items():
        target = project / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
    (project / "good.txt").write_bytes(b"abc\n")
    (project / "unicode.txt").write_bytes(b"\xce\xa9\xf0\x9f\x98\x80\0")
    (project / "empty.txt").write_bytes(b"")
    (project / "bad.txt").write_bytes(b"\xff")
    profiles = []
    marker = str(tasks.count_cases(task, seed)) + "\n"
    if language == "l001":
        driver = project / "src/main.l001"
        driver.write_text(tasks.l001_driver(task, seed))
        (project / "l001.toml").write_text('[project]\nname="agent_acceptance"\nlanguage="0.1"\nentry="src/main.l001"\n')
    elif language == "python":
        driver = project / "driver.py"
        driver.write_text(tasks.python_driver(task, seed))
        (project / "src/support.py").write_text(tasks.PY_SUPPORT)
    else:
        driver = project / "driver.cpp"
        driver.write_text(tasks.cpp_driver(task, seed))
        (project / "src/support.hpp").write_text(tasks.CPP_SUPPORT)
    for profile in ("debug", "release"):
        artifact = project / ("accepted-" + profile)
        if language == "python":
            command = ["/usr/bin/python3", *(["-O"] if profile == "release" else []), "driver.py"]
            built = None
        elif language == "cpp":
            flags = ["-std=c++20", "-O2" if profile == "release" else "-O0", "-g", "-fno-fast-math", "-ffp-contract=off"]
            built = invoke(project, ["/usr/bin/g++", *flags, "-Isrc", "driver.cpp", "-o", artifact.name])
            command = ["/work/" + artifact.name]
        else:
            argv = ["/l001c", "build", "/work", "--cc", "/usr/bin/gcc", "-o", "/work/" + artifact.name]
            if profile == "release":
                argv.append("--release")
            built = invoke(project, argv, compiler)
            command = ["/work/" + artifact.name]
        item = {"profile": profile, "build": built, "run": None, "artifact_sha256": None}
        profiles.append(item)
        if built and (built["exit_status"] != 0 or built["timed_out"] or built["output_truncated"]):
            break
        item["artifact_sha256"] = hashlib.sha256((driver if language == "python" else artifact).read_bytes()).hexdigest()
        item["run"] = invoke(project, command, timeout=6)
        ran = item["run"]
        if ran["exit_status"] != 0 or ran["timed_out"] or ran["output_truncated"] or ran["stdout"] != marker or ran["stderr"]:
            break
    passed = len(profiles) == 2 and all(item["run"] is not None and item["run"]["exit_status"] == 0 and
             not item["run"]["timed_out"] and not item["run"]["output_truncated"] and
             item["run"]["stdout"] == marker and not item["run"]["stderr"] for item in profiles)
    return {"version": 1, "language": language, "task": task, "seed": seed, "passed": passed,
            "planned_cases_per_profile": tasks.count_cases(task, seed),
            "completed_cases": sum(tasks.count_cases(task, seed) for item in profiles if item["run"] and
                                   item["run"]["exit_status"] == 0 and not item["run"]["timed_out"] and
                                   not item["run"]["output_truncated"] and item["run"]["stdout"] == marker and not item["run"]["stderr"]),
            "driver_sha256": hashlib.sha256(driver.read_bytes()).hexdigest(), "profiles": profiles,
            "isolation": "bubblewrap unshared namespaces; read-only /usr; no project/credential mounts or network; bounded resources"}
