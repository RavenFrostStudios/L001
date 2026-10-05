#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Counted native Windows x64/MSVC matrix; Linux execution cannot establish support."""

import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import struct
import subprocess
import sys
import time


MODES = ("debug", "release")
FAMILIES = ("scalar", "ownership", "modules", "std", "ffi", "tooling", "process", "layout")
FIXTURES = (
    ("all_scalars", "scalar", "scalar/all_scalars.l001", 0),
    ("floats", "scalar", "float/operations.l001", 0),
    *((name, "ownership", f"m2_matrix/{name}.l001", 0) for name in
      ("records_calls", "borrow_paths", "array_paths", "text_paths", "owned_paths", "error_paths")),
    *((name, "ownership", f"m2_matrix/{name}.l001", 101) for name in
      ("empty_oob", "full_oob", "order_trap", "argument_trap")),
    ("aggregates", "layout", "layout/aggregates.l001", 0),
)
EXTRAS = (
    ("module_forward", "modules"), ("module_cycle", "modules"),
    ("private_access", "modules"), ("m3_application", "ffi"),
    ("m3_missing_arg", "ffi"), ("m3_write_error", "ffi"),
    ("ffi_effect_reject", "ffi"), ("streams", "std"),
    ("argv", "process"), ("driver_run", "process"),
    ("fs_roundtrip", "std"), ("fs_errors", "std"),
    ("format", "tooling"), ("inspection", "tooling"),
    ("edit_preview_apply_stale", "tooling"), ("json_negative", "scalar"),
    ("timeout", "process"), ("missing_tool", "process"),
    ("layout_facts", "layout"), ("emit", "tooling"),
)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def expected_cases():
    return {(mode, name): family for mode in MODES for name, family in
            [(name, family) for name, family, _, _ in FIXTURES] + list(EXTRAS)}


def validate_report(report, workspace):
    require(report.get("schemaVersion") == 1 and report.get("status") == "passed",
            "matrix is unrun or failed")
    host = report.get("host", {})
    require(host.get("system") == "Windows" and host.get("pythonPlatform") == "win32"
            and host.get("machine", "").upper() in ("AMD64", "X86_64")
            and host.get("pointerBits") == 64, "matrix was not native Windows x64")
    require(re.fullmatch(r"[0-9a-f]{40}", report.get("revision", "")), "missing committed revision")
    require(report.get("ownerDecision") == "Windows support required", "missing owner decision")
    require(all(report.get("tools", {}).get(key) for key in
                ("cmake", "ninja", "msvc", "python")), "missing tool versions")
    require(re.fullmatch(r"Microsoft \(R\) C/C\+\+ Optimizing Compiler Version [0-9.]+ for x64",
                         report["tools"]["msvc"]), "missing actual MSVC version banner")
    cases = report.get("cases", [])
    expected = expected_cases()
    require(len(cases) == len(expected), "omitted or duplicate matrix cases")
    actual = {(case.get("mode"), case.get("id")): case.get("family") for case in cases}
    require(actual == expected, "wrong, omitted or duplicate matrix coverage")
    commands = report.get("commands", [])
    require(commands, "no executed commands")
    for command in commands:
        require(isinstance(command.get("argv"), list) and command["argv"]
                and type(command.get("exitStatus")) is int
                and command.get("exitStatus") == command.get("expectedStatus")
                and isinstance(command.get("elapsedSeconds"), (int, float))
                and command["elapsedSeconds"] >= 0, "failed or incomplete command")
    for case in cases:
        indices = case.get("commandIndices", [])
        require(case.get("status") == "passed" and indices
                and all(type(i) is int and 0 <= i < len(commands) for i in indices),
                "unexecuted or failed matrix case")
    for mode in MODES:
        for family in FAMILIES:
            require(any(case["mode"] == mode and case["family"] == family for case in cases),
                    "missing family/mode")
        require(any(Path(command["argv"][0].replace("\\", "/")).name == f"compiler-{mode}.exe" for command in commands),
                "missing actual compiler invocation")
        require(any(command["argv"][0].endswith(f"all_scalars-{mode}.exe") for command in commands),
                "compile-only matrix")
    artifacts = report.get("artifacts", [])
    require(artifacts, "missing artifacts")
    require(all(any(item.get("path") == f"compiler-{mode}.exe" for item in artifacts)
                for mode in MODES), "missing compiler binaries")
    for item in artifacts:
        relative = Path(item.get("path", ""))
        require(not relative.is_absolute() and ".." not in relative.parts and relative.parts,
                "unsafe artifact path")
        path = (workspace / relative).resolve()
        require(path.is_relative_to(workspace.resolve()) and path.is_file()
                and not path.is_symlink() and path.stat().st_size == item.get("size")
                and digest(path) == item.get("sha256"), "absent or changed artifact")
    require(report.get("totalCases") == len(expected), "incorrect case total")
    require(report.get("familyCounts") == dict(Counter(f"{case['mode']}:{case['family']}" for case in cases)),
            "incorrect family counts")


class Matrix:
    def __init__(self, root, workspace):
        self.root = root
        self.workspace = workspace
        self.commands = []
        self.cases = []
        self.mode = ""
        self.compiler = None
        self.workspace_created = False
        self.report = {"schemaVersion": 1, "status": "failed",
                       "ownerDecision": "Windows support required",
                       "host": {"system": platform.system(), "pythonPlatform": sys.platform,
                                "machine": platform.machine(), "pointerBits": struct.calcsize("P") * 8,
                                "release": platform.release(), "version": platform.version()},
                       "commands": self.commands, "cases": self.cases, "tools": {}}

    def command(self, argv, expected=0, cwd=None, timeout=180):
        argv = [str(arg) for arg in argv]
        start = time.monotonic()
        result = subprocess.run(argv, cwd=cwd or self.workspace, capture_output=True, timeout=timeout)
        index = len(self.commands)
        out = self.workspace / "logs" / f"{index:04d}.stdout"
        err = self.workspace / "logs" / f"{index:04d}.stderr"
        out.write_bytes(result.stdout)
        err.write_bytes(result.stderr)
        self.commands.append({"argv": argv, "cwd": str(cwd or self.workspace),
                              "exitStatus": result.returncode, "expectedStatus": expected,
                              "elapsedSeconds": time.monotonic() - start,
                              "stdout": out.relative_to(self.workspace).as_posix(),
                              "stderr": err.relative_to(self.workspace).as_posix()})
        require(result.returncode == expected,
                f"command {index} returned {result.returncode}, expected {expected}: {argv!r}\n"
                + (result.stdout + result.stderr).decode("utf-8", errors="replace")[-4000:])
        return result

    def case(self, name, family, action):
        first = len(self.commands)
        action()
        self.cases.append({"id": name, "family": family, "mode": self.mode,
                           "status": "passed", "commandIndices": list(range(first, len(self.commands)))})
        print(f"L001_WINDOWS_CASE={self.mode}:{family}:{name}", flush=True)

    def compile(self, source, name):
        binary = self.workspace / f"{name}-{self.mode}.exe"
        args = [self.compiler, "build", source, "--cc", "cl", "-o", binary]
        if self.mode == "release":
            args.append("--release")
        self.command(args)
        require(binary.is_file(), "backend did not produce executable")
        return binary

    def run(self, binary, args=(), status=0, stdout=b"", stderr=b""):
        result = self.command([binary, *args], expected=status)
        require(result.stdout == stdout, f"stdout byte mismatch: {binary.name}: {result.stdout!r}")
        if status == 101:
            require(re.search(rb"L001 runtime trap at source line [1-9][0-9]*", result.stderr),
                    "expected language trap has no source origin")
        else:
            require(result.stderr == stderr, f"stderr byte mismatch: {binary.name}: {result.stderr!r}")

    def reject(self, source, fragment, require_span=True):
        result = self.command([self.compiler, "check", source, "--diagnostics", "json"], expected=1)
        envelope = json.loads(result.stdout)
        require(envelope["status"] == 1 and envelope["diagnostics"], "missing JSON source diagnostics")
        diagnostic = envelope["diagnostics"][0]
        require(fragment in json.dumps(envelope) and diagnostic.get("file")
                and (not require_span or diagnostic.get("span") is not None),
                "wrong or unspanned source error")

    def profiles(self):
        require(sys.platform == "win32" and struct.calcsize("P") == 8, "requires native Windows x64")
        self.workspace.mkdir(parents=True, exist_ok=False)
        self.workspace_created = True
        (self.workspace / "logs").mkdir()
        self.report["revision"] = self.command(["git", "rev-parse", "HEAD"], cwd=self.root).stdout.decode().strip()
        dirty = self.command(["git", "status", "--porcelain", "--untracked-files=all"], cwd=self.root).stdout
        self.report["cleanCheckout"] = not dirty.strip()
        for key, argv in (("cmake", ["cmake", "--version"]), ("ninja", ["ninja", "--version"]),
                          ("python", [sys.executable, "--version"]), ("msvc", ["cl", "/?"])):
            result = self.command(argv)
            text = (result.stdout + result.stderr).decode("utf-8", errors="replace")
            if key == "msvc":
                banner = re.search(r"Microsoft \(R\) C/C\+\+ Optimizing Compiler Version [0-9.]+ for x64", text)
                require(banner is not None, "cl did not report an x64 compiler version")
                self.report["tools"][key] = banner.group(0)
            else:
                self.report["tools"][key] = text.splitlines()[0]
        errno_source = self.workspace / "errno.c"
        errno_source.write_text('#include <errno.h>\n#include <stdio.h>\nint main(void) { printf("%d", EILSEQ); }\n')
        errno_binary = self.workspace / "errno.exe"
        self.command(["cl", "/nologo", "/std:c17", errno_source,
                      "/Fo:" + str(self.workspace / "errno.obj"), "/Fe:" + str(errno_binary)])
        self.report["eilseq"] = int(self.command([errno_binary]).stdout)
        for mode in MODES:
            self.mode = mode
            build = self.root / "build" / f"windows-{mode}"
            self.command(["cmake", "-S", self.root, "-B", build, "-G", "Ninja",
                          f"-DCMAKE_BUILD_TYPE={mode.title()}"])
            self.command(["cmake", "--build", build, "--parallel", "2"], timeout=600)
            self.compiler = self.workspace / f"compiler-{mode}.exe"
            shutil.copy2(build / "l001c.exe", self.compiler)
            self.command([self.compiler, "doctor", "--cc", "cl"])
            self.profile()

    def profile(self):
        fixtures = self.root / "tests" / "fixtures"
        for name, family, source, status in FIXTURES:
            self.case(name, family, lambda n=name, s=source, code=status:
                      self.run(self.compile(fixtures / s, n), status=code))
        self.case("module_forward", "modules", lambda:
                  self.run(self.compile(fixtures / "modules/basic/src/main.l001", "module_forward")))
        self.case("module_cycle", "modules", lambda:
                  self.reject(fixtures / "modules/cycle/src/main.l001", "L001-MOD", require_span=False))
        self.case("private_access", "modules", lambda:
                  self.reject(fixtures / "modules/private/src/main.l001", "L001-MOD", require_span=False))
        project = self.workspace / f"app-{self.mode}"
        shutil.copytree(fixtures / "m3_integration/project", project)
        # The CRT provides the math functions on MSVC; this manifest is target-specific.
        manifest = project / "l001.toml"
        manifest.write_text(manifest.read_text(encoding="utf-8").replace('libraries = ["m"]', 'libraries = []'),
                            encoding="utf-8", newline="")
        app = self.workspace / f"application-{self.mode}.exe"
        target = self.workspace / f"roundtrip-{self.mode}-\u00e9-\u96ea with space.bin"
        def application():
            nonlocal app
            app = self.compile(project, "application")
            self.run(app, [target], stdout=b"42!\n", stderr=b"io-ok\n")
            require(target.read_bytes() == b"\xc3\xa9\0Z", "M3 byte round-trip mismatch")
            metadata = json.loads(Path(str(app) + ".build.json").read_text(encoding="utf-8"))
            require(metadata["ffi_trust_boundaries"] == ["l001_integration_twice"], "missing FFI trust data")
        self.case("m3_application", "ffi", application)
        self.case("m3_missing_arg", "ffi", lambda: self.run(app, status=10))
        directory = self.workspace / f"directory-{self.mode}"
        directory.mkdir()
        self.case("m3_write_error", "ffi", lambda: self.run(app, [directory], status=20, stdout=b"42!\n"))
        native = project / "src/app/native.l001"
        original_native = native.read_bytes()
        native.write_bytes(original_native.replace(b"-> I64 !{ffi} {", b"-> I64 {"))
        self.case("ffi_effect_reject", "ffi", lambda: self.reject(project, "must declare"))
        native.write_bytes(original_native)
        self.case("streams", "std", lambda: self.run(
            self.compile(fixtures / "console_process/streams.l001", "streams"),
            stdout=b"-42\n18446744073709551615\n\xc3\xa9\0Z\nQ\n", stderr=b"17\n23\nE\0R\n"))
        self.case("argv", "process", lambda: self.run(
            self.compile(fixtures / "console_process/process_args.l001", "argv"),
            ["alpha beta", "\u00e9", ""], stdout=b"3\nalpha beta\n\xc3\xa9\n\n"))
        def driver_run():
            source = self.workspace / f"source-{self.mode}-\u00e9-\u96ea space"
            (source / "src").mkdir(parents=True)
            shutil.copy2(fixtures / "console_process/process_args.l001", source / "src/main.l001")
            (source / "l001.toml").write_text('[project]\nname = "driver"\nentry = "src/main.l001"\nlanguage = "0.1"\n')
            output = self.workspace / f"driver-{self.mode}-\u00e9-\u96ea space.exe"
            args = [self.compiler, "run", source, "--cc", "cl", "-o", output]
            if self.mode == "release":
                args.append("--release")
            result = self.command([*args, "--", "alpha beta", "\u00e9", ""])
            require(result.stdout == b"3\nalpha beta\n\xc3\xa9\n\n", "driver Unicode/empty argv mismatch")
            require(json.loads(Path(str(output) + ".run.json").read_text())["status"] == 0,
                    "driver did not retain child status")
        self.case("driver_run", "process", driver_run)
        self.case("fs_roundtrip", "std", lambda:
                  self.run(self.compile(fixtures / "filesystem/roundtrip.l001", "fs_roundtrip"), [target]))
        invalid = self.workspace / f"invalid-{self.mode}.bin"
        invalid.write_bytes(b"\xff\0")
        sentinel = self.workspace / f"sentinel-{self.mode}"
        sentinel.write_bytes(b"sentinel")
        def fs_errors():
            source = self.workspace / f"fs_errors-{self.mode}.l001"
            text = (fixtures / "filesystem/errors.l001").read_text(encoding="utf-8")
            require(text.count('(&malformed), 84)') == 1, "errno fixture changed")
            source.write_text(text.replace('(&malformed), 84)',
                                           f'(&malformed), {self.report["eilseq"]})'), encoding="utf-8")
            self.run(self.compile(source, "fs_errors"),
                     [self.workspace / "absent", directory, invalid, sentinel])
            require(sentinel.read_bytes() == b"sentinel", "NUL path truncated and overwrote sentinel")
        self.case("fs_errors", "std", fs_errors)
        self.tooling(fixtures)
        self.case("json_negative", "scalar", lambda:
                  self.reject(fixtures / "scalar/range_i8.l001", "literal exceeds I8"))
        timeout_source = self.workspace / f"timeout-{self.mode}.l001"
        timeout_source.write_text("module timeout; fn main() -> I32 { while true {} return 0; }", encoding="utf-8")
        def timeout_case():
            binary = self.workspace / f"timeout-{self.mode}.exe"
            project = self.workspace / f"timeout-project-{self.mode}"
            (project / "src").mkdir(parents=True)
            shutil.copy2(timeout_source, project / "src/main.l001")
            (project / "l001.toml").write_text('[project]\nname = "timeout"\nentry = "src/main.l001"\nlanguage = "0.1"\n')
            build = [self.compiler, "build", project, "--cc", "cl", "-o", binary, "--incremental"]
            args = [self.compiler, "run", project, "--cc", "cl", "-o", binary,
                    "--incremental", "--timeout-ms", "5000"]
            if self.mode == "release":
                build.append("--release")
                args.append("--release")
            self.command(build)
            result = self.command(args, expected=124, timeout=30)
            require(b"timed out" in result.stderr, "timeout is not diagnosed")
        self.case("timeout", "process", timeout_case)
        self.case("missing_tool", "process", lambda:
                  self.command([self.compiler, "doctor", "--cc", "l001-absent-compiler.exe"], expected=3))
        def layout_facts():
            result = self.command([self.compiler, "inspect", "layout", "Text",
                                   fixtures / "layout/aggregates.l001", "--json"])
            facts = json.loads(result.stdout)["result"]
            require((facts["size"], facts["alignment"]) == (24, 8)
                    and facts["target_model"] == "c17-pointer64-align8-v1"
                    and facts["public_abi"] is False, "wrong target-private layout facts")
        self.case("layout_facts", "layout", layout_facts)
        def emit():
            for kind in ("hir", "mir", "c"):
                require(self.command([self.compiler, "emit", self.root / "examples/m0_exit.l001",
                                      "--kind", kind]).stdout, "empty representation")
        self.case("emit", "tooling", emit)

    def tooling(self, fixtures):
        project = self.workspace / f"metadata-{self.mode}"
        shutil.copytree(fixtures / "metadata/project", project)
        target = project / "src/app/lib.l001"
        def formatting():
            source = self.workspace / f"format-{self.mode}.l001"
            shutil.copy2(fixtures / "formatter/mixed.l001", source)
            self.command([self.compiler, "fmt", source])
            formatted = source.read_bytes()
            self.command([self.compiler, "fmt", source])
            require(source.read_bytes() == formatted, "formatter not idempotent")
            self.command([self.compiler, "fmt", source, "--check"])
        self.case("format", "tooling", formatting)
        self.case("inspection", "tooling", lambda:
                  self.command([self.compiler, "inspect", "callers", "app.lib.twice", project, "--json"]))
        def edit():
            metadata = json.loads(self.command([self.compiler, "check", project, "--dump-metadata"]).stdout)
            item = next(f for f in metadata["functions"] if f["qualified_name"] == "app.lib.twice")
            original = target.read_bytes()
            request = {"schema_version": 1, "document": "src/app/lib.l001",
                       "expected_hash": item["document_hash"], "symbol": "app.lib.twice",
                       "replacement": "pub fn twice(value: I32) -> I32 { return value + value + 1; }"}
            path = self.workspace / f"request-{self.mode}.json"
            path.write_text(json.dumps(request), encoding="utf-8")
            preview = json.loads(self.command([self.compiler, "edit", path, project, "--json"]).stdout)
            require(preview["status"] == "preview" and target.read_bytes() == original, "preview wrote source")
            request["apply"] = True
            path.write_text(json.dumps(request), encoding="utf-8")
            applied = json.loads(self.command([self.compiler, "edit", path, project, "--json"]).stdout)
            require(applied["status"] == "applied" and target.read_bytes() != original, "edit was not applied")
            changed = target.read_bytes()
            stale = json.loads(self.command([self.compiler, "edit", path, project, "--json"], expected=1).stdout)
            require(stale["error"]["code"] == "L001-EDIT-002" and target.read_bytes() == changed,
                    "stale edit changed source")
            self.command([self.compiler, "check", project])
        self.case("edit_preview_apply_stale", "tooling", edit)

    def finish(self, error=None):
        if not self.workspace_created:
            return
        self.report["totalCases"] = len(self.cases)
        self.report["familyCounts"] = dict(Counter(f"{case['mode']}:{case['family']}" for case in self.cases))
        self.report["status"] = "failed" if error else "passed"
        if error:
            self.report["reason"] = str(error)
        self.report["artifacts"] = [{"path": path.relative_to(self.workspace).as_posix(),
                                     "size": path.stat().st_size, "sha256": digest(path)}
                                    for path in sorted(self.workspace.rglob("*"))
                                    if path.is_file() and path.name != "report.json"
                                    and not any(part.startswith(".") for part in path.relative_to(self.workspace).parts)]
        if not error:
            validate_report(self.report, self.workspace)
        report = self.workspace / "report.json"
        report.write_text(json.dumps(self.report, indent=2) + "\n", encoding="utf-8", newline="")
        print(f"L001_WINDOWS_REPORT_SHA256={digest(report)}")
        print(f"L001_WINDOWS_TOTAL_CASES={len(self.cases)}")
        print(f"L001_WINDOWS_REVISION={self.report.get('revision', '')}")
        print(f"L001_WINDOWS_NATIVE_HOST={platform.system()}:{platform.machine()}:{sys.platform}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-root", type=Path, required=True)
    parser.add_argument("--workspace", type=Path, required=True)
    args = parser.parse_args()
    matrix = Matrix(args.source_root.resolve(), args.workspace.resolve())
    error = None
    try:
        matrix.profiles()
    except (ValueError, OSError, subprocess.TimeoutExpired) as exc:
        error = exc
        print(f"Windows matrix: {exc}", file=sys.stderr)
    matrix.finish(error)
    return 2 if error else 0


if __name__ == "__main__":
    sys.exit(main())
