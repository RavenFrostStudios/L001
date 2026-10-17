#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Batch native compilation, not assertions: every fixture runs in a fresh process."""
import argparse
from pathlib import Path
import re
import subprocess


def run(argv):
    result = subprocess.run(list(map(str, argv)), capture_output=True, timeout=120)
    assert result.returncode == 0, (argv, result.returncode, result.stdout, result.stderr)
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--cc", required=True)
    parser.add_argument("--cases", type=int, required=True)
    args = parser.parse_args()
    rows = [line.split("\t") for line in (args.workspace / "cases.tsv").read_text().splitlines()]
    assert len(rows) == args.cases > 0
    combined = "module probe;\n"
    trap_lines = {}
    for index, row in enumerate(rows):
        assert len(row) == 3 and int(row[0]) == index
        original = (args.workspace / f"case-{index}.l001").read_text()
        assert original.startswith("module probe;\n")
        body = original.removeprefix("module probe;\n")
        # These are generated integer fixtures with only calc/main declarations,
        # not arbitrary user source. Rename both declarations and their call sites.
        names = re.findall(r"\bfn\s+(\w+)\s*\(", body)
        assert names in (["main"], ["calc", "main"], ["source", "main"]), names
        first_line = combined.count("\n") + 1
        trap_lines[index] = {first_line, first_line + 1}
        body = re.sub(r"\b(calc|source|main)\b", lambda match: f"case_{index}_{match[0]}", body)
        combined += body
    combined += "fn main() -> I32 { return 0; }\n"
    source = args.workspace / "batch.l001"
    source.write_text(combined)
    native_flags = ["-fuse-ld=lld"] if "clang" in Path(args.cc).name else []
    for profile in ("debug", "release", "sanitized"):
        reference = args.workspace / f"batch-{profile}"
        if profile != "sanitized":
            flags = ["--release"] if profile == "release" else []
            run([args.compiler, "build", source, "-o", reference, "--cc", args.cc, *flags])
        included = args.workspace / ("batch-debug.c" if profile == "sanitized" else f"batch-{profile}.c")
        wrapper = args.workspace / f"dispatch-{profile}.c"
        wrapper.write_text('#define main original_entry\n#include "' + included.name + '"\n#undef main\n'
                           'int main(int argc, char **argv) { if (argc != 2) return 2; switch (atoi(argv[1])) {\n'
                           + "".join(f"case {index}: return (int)l001_fn_case_{index}_main();\n" for index in range(len(rows)))
                           + "default: return 2; } }\n")
        executable = args.workspace / f"dispatch-{profile}"
        flags = ["-std=c17", "-O0" if profile == "debug" else "-O2"]
        if profile == "sanitized":
            flags += ["-fsanitize=undefined,signed-integer-overflow,shift", "-fno-sanitize-recover=all"]
        run([args.cc, *native_flags, *flags, wrapper, "-o", executable])
        for index, (_, expected, label) in enumerate(rows):
            result = subprocess.run([str(executable), str(index)], capture_output=True, timeout=5)
            if expected == "trap":
                match = re.fullmatch(rb"L001 runtime trap at source line ([0-9]+)\n", result.stderr)
                assert result.returncode == 101 and match and int(match[1]) in trap_lines[index], (label, profile, result)
            else:
                assert result.returncode == int(expected) and not result.stderr, (label, profile, expected, result)
    print(f"integer batch: {len(rows)} fixtures x 3 modes, all original oracle/status/trap checks")


if __name__ == "__main__":
    main()
