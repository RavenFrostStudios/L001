#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Native tool orchestration only; all language compilation is in main.l001."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def invoke(argv, timeout):
    completed = subprocess.run(argv, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                               timeout=timeout, check=False)
    sys.stdout.buffer.write(completed.stdout)
    sys.stderr.buffer.write(completed.stderr)
    return completed.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("-o", "--output", type=Path, required=True)
    parser.add_argument("--seedc", type=Path, required=True)
    parser.add_argument("--cc", default="cl" if os.name == "nt" else "gcc")
    parser.add_argument("--release", action="store_true")
    parser.add_argument("--emit-only", action="store_true")
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    seedc = args.seedc.resolve(strict=True)
    output = args.output.absolute()
    if output.exists() or output.is_symlink() or not output.parent.is_dir():
        parser.error("output must be a new path in an existing directory")
    if output.resolve() == source:
        parser.error("source and output must differ")
    with tempfile.TemporaryDirectory(prefix="l001-seed-", dir=output.parent) as directory:
        workspace = Path(directory)
        generated = workspace / "program.c"
        status = invoke([str(seedc), str(source), str(generated)], 30)
        if status:
            return status
        artifact = generated
        if not args.emit_only:
            artifact = workspace / ("program.exe" if os.name == "nt" else "program")
            msvc = Path(args.cc).name.lower() in ("cl", "cl.exe")
            if msvc:
                command = [args.cc, "/nologo", "/std:c17", "/TC", "/fp:strict",
                           "/O2" if args.release else "/Od", str(generated),
                           "/Fo:" + str(workspace) + os.sep, "/Fe:" + str(artifact)]
            else:
                command = [args.cc, "-std=c17", "-O2" if args.release else "-O0",
                           "-fno-fast-math", "-ffp-contract=off", str(generated), "-o", str(artifact)]
                if "clang" in Path(args.cc).name:
                    command.insert(1, "-fuse-ld=lld")
            status = invoke(command, 60)
            if status:
                return 3
        # Exclusive creation also protects against a destination appearing during a build.
        created = False
        try:
            with output.open("xb") as stream:
                created = True
                with artifact.open("rb") as incoming:
                    shutil.copyfileobj(incoming, stream)
            if not args.emit_only and os.name != "nt":
                output.chmod(0o755)
        except BaseException:
            if created:
                output.unlink(missing_ok=True)
            raise
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except subprocess.TimeoutExpired:
        print("seed driver: child command timed out", file=sys.stderr)
        sys.exit(3)
    except OSError as error:
        print(f"seed driver: {error}", file=sys.stderr)
        sys.exit(2)
