#!/usr/bin/env bash
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
compiler="${L001_TEST_COMPILER:-$tmp/l001c}"
if [[ ! -f "$compiler" ]]; then
    bash "$root/tests/build_compiler.sh" "$compiler"
fi

python3 "$root/benchmarks/agent/run.py" --output "$tmp/dry" \
    --tasks scalar_checked_edges --seeds 1,2 --contexts cold,reused > "$tmp/dry.log"
env -u L001_AGENT_TEST_CRED python3 "$root/benchmarks/agent/run.py" \
    --output "$tmp/no-credentials" --tasks scalar_checked_edges \
    --adapter-command /usr/bin/python3 --execute \
    --credential-env L001_AGENT_TEST_CRED > "$tmp/no-credentials.log"

L001_AGENT_TEST_CRED=sk-fake-secret-123456 python3 "$root/benchmarks/agent/run.py" \
    --output "$tmp/mock" --tasks scalar_checked_edges --seeds 1,2,3,4 \
    --contexts cold,reused --repeats 2 --timeout-ms 700 \
    --adapter-command /usr/bin/python3 \
    --adapter-arg "$root/benchmarks/agent/fake_adapter.py" \
    --model-settings-file "$root/tests/fixtures/agent/model-settings.json" \
    --compiler "$compiler" --execute --local-adapter > "$tmp/mock.log"

L001_AGENT_TEST_CRED=sk-fake-secret-123456 python3 "$root/benchmarks/agent/run.py" \
    --output "$tmp/reuse" --tasks array_even_summary,sort_first_duplicate \
    --seeds 2 --contexts cold,reused --timeout-ms 1000 \
    --adapter-command /usr/bin/python3 \
    --adapter-arg "$root/benchmarks/agent/fake_adapter.py" \
    --compiler "$compiler" --execute --local-adapter > "$tmp/reuse.log"

python3 - "$tmp" <<'PY'
import json
import os
from pathlib import Path
import sys

base = Path(sys.argv[1])
dry = json.loads((base / "dry/summary.json").read_text())
missing = json.loads((base / "no-credentials/summary.json").read_text())
mock = json.loads((base / "mock/summary.json").read_text())
reuse = json.loads((base / "reuse/summary.json").read_text())
assert dry["provider_work"] == "unrun_no_execute"
assert dry["planned_attempts"] == 4 and dry["executed_attempts"] == 0
assert missing["provider_work"] == "unrun_missing_credentials"
assert missing["executed_attempts"] == 0
assert mock["provider_work"] == "unrun_mock_only"
assert mock["planned_attempts"] == mock["executed_attempts"] == 16
assert mock["counts"] == {"passed": 4, "adapter_failed": 4,
                           "timeout": 4, "acceptance_failed": 4}
assert mock["comparison_targets_pending"] == ["Python", "C++"]
assert mock["environment"]["model_settings"] == {"model": "offline-fake", "temperature": 0}
cc = os.environ.get("L001_TEST_CC", "gcc")
family = "clang" if "clang" in Path(cc).name else "gcc"
assert mock["environment"]["native_compiler"] == cc
assert mock["environment"]["native_profiles"] == [family + " debug", family + " release"]
assert family in mock["environment"]["native_compiler_version"].lower()
assert mock["aggregate_accounting"]["prompt_bytes"] == sum(
    a["accounting"]["prompt_bytes"] for a in mock["attempts"])
assert mock["aggregate_accounting"]["reference_bytes"] == sum(
    a["accounting"]["reference_bytes"] for a in mock["attempts"])
assert mock["aggregate_accounting"]["adapter_reported_usage"]["prompt_tokens"] == {
    "total": 132, "reported_attempts": 12}
assert mock["aggregate_accounting"]["adapter_reported_usage"]["reasoning_tokens"] == {
    "total": None, "reported_attempts": 0}
assert len(list((base / "mock/raw").glob("*.json"))) == 16
assert {a["repeat"] for a in mock["attempts"]} == {1, 2}
for item in mock["attempts"]:
    raw = json.loads((base / "mock" / item["raw_path"]).read_text())
    assert raw["status"] == item["status"]
    assert raw["accounting"]["setup_bytes"] > 0
    assert raw["accounting"]["setup_time_ms"] >= 0
    assert raw["accounting"]["prompt_bytes"] > 0
    assert raw["accounting"]["reference_bytes"] > 0
    assert raw["accounting"]["adapter_wall_ms"] >= 0
    assert raw["request"]["references"]
    assert raw["request"]["model_settings"]["model"] == "offline-fake"
    assert "acceptance" not in raw["request"]
    if item["status"] in ("adapter_failed", "timeout"):
        assert raw["acceptance"] is None
    if item["status"] == "adapter_failed":
        assert raw["adapter_response"]["status"] == "failed"
        assert raw["adapter_process"]["exit_code"] == 7
    if item["status"] == "timeout":
        assert raw["adapter_process"]["timed_out"]
        assert "partial timeout output" in raw["adapter_process"]["stdout"]
        assert raw["accounting"]["usage"] is None
    else:
        assert raw["accounting"]["usage"]["prompt_tokens"] == 11
    if item["status"] == "passed":
        assert raw["acceptance"]["passed"]
        assert len(raw["acceptance"]["profiles"]) == 2
    if item["status"] == "acceptance_failed":
        assert not raw["acceptance"]["passed"]
assert reuse["counts"]["adapter_failed"] == 4
by_key = {(a["context_mode"], a["task_id"]): a for a in reuse["attempts"]}
assert by_key[("cold", "sort_first_duplicate")]["accounting"]["reference_bytes"] > 0
assert by_key[("reused", "sort_first_duplicate")]["accounting"]["reference_bytes"] == 0
assert by_key[("reused", "array_even_summary")]["accounting"]["reference_bytes"] > 0
for path in (base / "mock").rglob("*.json"):
    if "workspaces" in path.parts:
        continue
    text = path.read_text()
    assert "sk-fake-secret-123456" not in text
    assert "fake-token-123" not in text
    assert "fake-password" not in text
    assert "fake-timeout-token" not in text
print("AGENT_HARNESS_MOCK=4_pass,4_failure,4_timeout,4_rejected")
print("AGENT_PROVIDER_WORK=unrun")
PY

echo "L001_CASES=22"
