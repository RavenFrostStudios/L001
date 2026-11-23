#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Explicit checkout or pinned, inventory-bound source-snapshot privacy checks.

The pin is supplied by the reviewing worker/operator, not read from the snapshot.
Hashes establish consistency, not a signature, human approval or clean CI.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import subprocess

IDENTITY = "source-snapshot-v1.json"
PIN = "L001_SOURCE_SNAPSHOT_SHA256"
GENERATED = {"build", "__pycache__", ".l001-cache"}
PRIVATE = {".git", ".aws", ".codex", ".agents", ".ssh", "credentials", "secrets", "private"}
MAX_FILES = 4000
MAX_BYTES = 128 * 1024 * 1024


class PrivacyError(ValueError):
    pass


def require(ok, reason):
    if not ok:
        raise PrivacyError(reason)


def digest(path):
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(65536), b""):
            result.update(block)
    return result.hexdigest()


def object_hash(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def safe_name(name):
    require(isinstance(name, str) and name and "\\" not in name and "\x00" not in name,
            "invalid inventory path")
    path = PurePosixPath(name)
    require(path.parts and not path.is_absolute() and path.as_posix() == name and
            all(part not in (".", "..") for part in path.parts), "inventory path escapes source")
    for part in path.parts:
        lower = part.casefold()
        # This existing namespace-visibility fixture is language source, not an
        # internal-notes directory. Its bytes still require the exact inventory.
        visibility_fixture = lower == "private" and path.parts[:4] == (
            "tests", "fixtures", "modules", "private")
        require((lower not in PRIVATE or visibility_fixture) and
                not lower.startswith(("codexbell", ".codexbell", ".env"))
                and lower not in ("id_rsa", "id_ed25519"), "private/Bell path in frozen source")
    require(not any(part in GENERATED for part in path.parts), "generated path in source inventory")


def inventory(root):
    """Complete source files, not just compiler inputs; generated trees excluded."""
    root = Path(root).resolve()
    files, total = {}, 0
    for directory, dirs, names in os.walk(root, followlinks=False):
        for name in dirs + names:
            require(not (Path(directory) / name).is_symlink(), "symlink in frozen source")
        dirs[:] = sorted(name for name in dirs if name not in GENERATED)
        for name in sorted(dirs):
            safe_name((Path(directory) / name).relative_to(root).as_posix())
        for name in sorted(names):
            path = Path(directory) / name
            relative = path.relative_to(root).as_posix()
            if relative == IDENTITY:
                continue
            safe_name(relative)
            require(path.is_file(), "nonregular file in frozen source")
            size = path.stat().st_size
            total += size
            require(len(files) < MAX_FILES and total <= MAX_BYTES, "source inventory limit exceeded")
            files[relative] = {"bytes": size, "sha256": digest(path)}
    require(files, "empty frozen inventory")
    return dict(sorted(files.items()))


def validate_inventory(files):
    require(isinstance(files, dict) and 0 < len(files) <= MAX_FILES, "invalid frozen inventory")
    total = 0
    for name, row in files.items():
        safe_name(name)
        require(name != IDENTITY and isinstance(row, dict) and set(row) == {"bytes", "sha256"},
                "invalid inventory entry")
        require(type(row["bytes"]) is int and row["bytes"] >= 0 and
                isinstance(row["sha256"], str) and re.fullmatch(r"[0-9a-f]{64}", row["sha256"]),
                "invalid inventory size/hash")
        total += row["bytes"]
    require(total <= MAX_BYTES, "source inventory limit exceeded")


def seal(root, files, origin):
    """Called only by explicit reviewed preparation/derivation, never by validate."""
    root = Path(root).resolve()
    validate_inventory(files)
    require(inventory(root) == files, "reviewed inventory does not match frozen bytes")
    data = {"version": 1, "kind": "frozen-source", "files": files,
            "inventorySha256": object_hash(files), "origin": origin}
    path = root / IDENTITY
    with path.open("x", encoding="utf-8") as stream:
        json.dump(data, stream, indent=2, sort_keys=True)
        stream.write("\n")
    return digest(path)


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, "duplicate snapshot identity key")
        result[key] = value
    return result


def validate(root, pin=None):
    root = Path(root).resolve()
    pin = os.environ.get(PIN) if pin is None else pin
    if (root / ".git").exists():
        require(not pin and not (root / IDENTITY).exists(), "ambiguous checkout/snapshot identity")
        # Explicit -C is not enough: inherited GIT_DIR/worktree variables can lie.
        env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
        env.update(GIT_OPTIONAL_LOCKS="0", GIT_CEILING_DIRECTORIES=str(root.parent))
        top = subprocess.run(["git", "-C", str(root), "rev-parse", "--show-toplevel"],
                             capture_output=True, text=True, env=env, timeout=10)
        require(top.returncode == 0 and Path(top.stdout.strip()).resolve() == root,
                "Git checkout root mismatch")
        tracked = subprocess.run(["git", "-C", str(root), "ls-files", "-z", "--full-name"],
                                 capture_output=True, text=True, env=env, timeout=10)
        require(tracked.returncode == 0, "cannot inspect tracked checkout files")
        names = [name for name in tracked.stdout.split("\0") if name]
        require(not any(part.casefold().startswith(("codexbell", ".codexbell"))
                        for name in names for part in PurePosixPath(name).parts),
                "tracked Bell file in checkout")
        return {"kind": "checkout", "trackedFileCount": len(names)}
    require(isinstance(pin, str) and re.fullmatch(r"[0-9a-f]{64}", pin),
            "plain source requires an explicit snapshot identity pin")
    path = root / IDENTITY
    require(not path.is_symlink() and path.is_file() and path.stat().st_size <= 4 * 1024 * 1024,
            "missing or invalid snapshot identity")
    require(digest(path) == pin, "snapshot identity pin mismatch")
    data = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique_object)
    require(isinstance(data, dict) and set(data) ==
            {"version", "kind", "files", "inventorySha256", "origin"} and
            type(data["version"]) is int and data["version"] == 1 and
            data["kind"] == "frozen-source", "invalid snapshot identity")
    require(isinstance(data["origin"], dict) and data["origin"].get("kind") in
            ("reviewed-publication", "checkout-copy", "derived-parity"), "invalid snapshot origin")
    validate_inventory(data["files"])
    require(object_hash(data["files"]) == data["inventorySha256"], "snapshot inventory hash mismatch")
    require(inventory(root) == data["files"], "frozen files missing, changed or unlisted")
    return {"kind": "frozen-source", "fileCount": len(data["files"]),
            "identitySha256": pin, "inventorySha256": data["inventorySha256"]}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", required=True, type=Path)
    args = parser.parse_args()
    try:
        result = validate(args.root)
        print("L001_SOURCE_PRIVACY=" + result["kind"])
    except (PrivacyError, OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.exit(1, "Source privacy check failed: " + str(exc) + "\n")
