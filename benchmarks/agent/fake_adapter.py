#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Deterministic, offline adapter used only by the harness smoke test."""

import json
from pathlib import Path
import sys
import time


request = json.load(sys.stdin)
seed = request["seed"]
if seed == 3:
    print("partial timeout output Bearer fake-timeout-token", flush=True)
    time.sleep(2)
    raise SystemExit(0)

if seed == 1:
    (Path(request["workspace"]) / "src/task_impl.l001").write_text("""module task_impl;
pub fn clamp(x: I64, low: I64, high: I64) -> I64 {
    if x < low { return low; }
    if x > high { return high; }
    return x;
}
pub fn checked_step(x: I8) -> Option<I8> {
    if x == 127 { return None; }
    return Some(x + 1);
}
""")

print(json.dumps({
    "protocol_version": 1,
    "status": "failed" if seed == 2 else "completed",
    "usage": {"prompt_tokens": 11, "completion_tokens": 7, "tool_calls": 2},
    "raw": {"message": "mock work", "api_key": "sk-fake-secret-123456",
            "authorization": "Bearer fake-token-123", "password": "fake-password"},
}))
if seed == 2:
    raise SystemExit(7)
