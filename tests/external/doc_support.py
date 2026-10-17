#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Bound and preserve build artifacts read by the Markdown link assertions."""

import hashlib
import json
import os
from pathlib import Path
import re
import shutil
from urllib.parse import unquote


MANIFEST = "doc-support-inputs-v1.json"
MAX_FILES = 1000
MAX_BYTES = 32 * 1024 * 1024
LINK_PATTERN = re.compile(r"(?<!!)\[[^\]]+\]\(([^)]+)\)")


class SupportError(ValueError):
    pass


def require(condition, reason):
    if not condition:
        raise SupportError(reason)


def sha_file(path, *, byte_limit=MAX_BYTES):
    digest = hashlib.sha256()
    total = 0
    with Path(path).open("rb") as stream:
        while block := stream.read(min(65536, byte_limit - total + 1)):
            total += len(block)
            require(total <= byte_limit, "documentation support byte limit exceeded while reading")
            digest.update(block)
    return digest.hexdigest()


def safe_path(root, candidate, *, must_exist=True):
    root = Path(root).resolve()
    candidate = Path(os.path.abspath(candidate))
    require(candidate.is_relative_to(root), "documentation target escapes project")
    current = root
    for part in candidate.relative_to(root).parts:
        current /= part
        require(not current.is_symlink(), f"documentation target contains a symlink: {current}")
    require(not must_exist or candidate.exists(), f"documentation target is missing: {candidate}")
    return candidate


def markdown(root):
    root = Path(root).resolve()
    files = [root / "README.md"] if (root / "README.md").exists() else []
    return files + sorted((root / "docs").glob("*.md")) + sorted((root / "docs/decisions").glob("*.md"))


def collect(root, *, max_files=MAX_FILES, max_bytes=MAX_BYTES):
    root = Path(root).resolve()
    require(type(max_files) is int and max_files > 0 and type(max_bytes) is int and max_bytes >= 0,
            "invalid documentation support limits")
    files, directories = {}, set()
    total = 0

    def add_file(path):
        nonlocal total
        path = safe_path(root, path)
        name = path.relative_to(root).as_posix()
        if name in files:
            return
        require(path.is_file(), "documentation support target is not a regular file")
        require(len(files) < max_files, "documentation support file limit exceeded")
        remaining = max_bytes - total
        total += path.stat().st_size
        require(total <= max_bytes, "documentation support byte limit exceeded")
        files[name] = sha_file(path, byte_limit=remaining)

    def add_directory(path):
        safe_path(root, path)
        directories.add(path.relative_to(root).as_posix())
        require(len(directories) <= max_files, "documentation support directory limit exceeded")

    for document in markdown(root):
        safe_path(root, document)
        for target in LINK_PATTERN.findall(document.read_text(encoding="utf-8")):
            if target.startswith(("http://", "https://", "mailto:")):
                continue
            local, _, _ = unquote(target).partition("#")
            path = safe_path(root, document.parent / local if local else document)
            if not path.is_relative_to(root / "build"):
                continue
            if path.is_file():
                add_file(path)
            elif path.is_dir():
                add_directory(path)
                for directory, dirs, names in os.walk(path, followlinks=False):
                    for name in sorted(dirs):
                        add_directory(Path(directory) / name)
                    for name in sorted(names):
                        add_file(Path(directory) / name)
            else:
                raise SupportError("documentation support target is not a file or directory")
    return {"version": 1, "files": dict(sorted(files.items())), "directories": sorted(directories)}


def validate(root, manifest, *, current_root=None):
    expected = collect(root)
    require(manifest == expected, "documentation support manifest is missing, changed or fabricated")
    if current_root is not None:
        require(manifest == collect(current_root), "documentation support differs from current tree")
    return expected


def stage(root, snapshot):
    root, snapshot = Path(root).resolve(), Path(snapshot).resolve()
    require(root != snapshot, "documentation support staging needs a separate snapshot")
    manifest = collect(root)
    target = snapshot / MANIFEST
    require(not target.exists() and not target.is_symlink(), "documentation support manifest already exists")
    for name in manifest["directories"]:
        path = safe_path(snapshot, snapshot / name, must_exist=False)
        path.mkdir(parents=True, exist_ok=True)
    for name, expected in manifest["files"].items():
        destination = safe_path(snapshot, snapshot / name, must_exist=False)
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.exists():
            require(destination.is_file() and sha_file(destination) == expected,
                    "documentation support staging conflicts with an existing artifact")
        else:
            shutil.copyfile(root / name, destination)
        require(sha_file(destination) == expected, "documentation support changed while copying")
    validate(snapshot, manifest, current_root=root)
    target.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return manifest
