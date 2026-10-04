#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Offline protocol fixture; not an independent performance implementation."""

import json
import os
from pathlib import Path
import sys
import time

from reference import calculate


if "--version" in sys.argv:
    print("l001-runtime-fake 1")
    raise SystemExit(0)
if "--build" in sys.argv:
    raise SystemExit(7 if os.environ.get("L001_RUNTIME_FAKE_BUILD_FAIL") else 0)

request = json.load(sys.stdin)
if os.environ.get("L001_RUNTIME_FAKE_SLEEP") == request["case_id"]:
    time.sleep(3)
contents = Path(request["file_path"]).read_bytes() if request["file_path"] else None
result = calculate(request["workload"], request["input"], contents)
if os.environ.get("L001_RUNTIME_FAKE_MUTATE") == request["case_id"] and request["file_path"]:
    Path(request["file_path"]).write_bytes(b"changed\n")
if os.environ.get("L001_RUNTIME_FAKE_CORRUPT") == request["case_id"]:
    result = {"incorrect": True}
print(json.dumps({"protocol_version": 1, "result": result}, ensure_ascii=False))
