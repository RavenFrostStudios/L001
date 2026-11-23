#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Independent Python differential oracle for examples/jsonl_metrics."""

import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile


def oracle_aggregate(raw_bytes: bytes) -> str:
    text = raw_bytes.decode("utf-8")
    total_lines = 0
    valid_events = 0
    invalid_lines = 0
    per_service: dict[str, dict[str, int]] = {}
    status_counts: dict[str, int] = {}

    for raw_line in text.split("\n"):
        if raw_line.endswith("\r"):
            raw_line = raw_line[:-1]
        if raw_line.strip(" \t\r\n") == "":
            continue
        total_lines += 1
        try:
            doc = json.loads(raw_line)
        except Exception:
            invalid_lines += 1
            continue
        if not isinstance(doc, dict):
            invalid_lines += 1
            continue
        svc = doc.get("service")
        st = doc.get("status")
        lat = doc.get("latency_ms")
        has_bytes = "bytes" in doc
        evt_bytes = doc.get("bytes", 0)
        if (
            not isinstance(svc, str)
            or len(svc) == 0
            or not isinstance(st, str)
            or len(st) == 0
            or isinstance(lat, bool)
            or not isinstance(lat, int)
            or lat < 0
            or lat > (1 << 63) - 1
        ):
            invalid_lines += 1
            continue
        if has_bytes:
            if isinstance(evt_bytes, bool) or not isinstance(evt_bytes, int) or evt_bytes < 0 or evt_bytes > (1 << 63) - 1:
                invalid_lines += 1
                continue
        else:
            evt_bytes = 0

        valid_events += 1
        is_err = 0 if st == "ok" else 1
        if svc in per_service:
            s = per_service[svc]
            s["count"] += 1
            s["error_count"] += is_err
            s["total_latency_ms"] += lat
            if lat > s["max_latency_ms"]:
                s["max_latency_ms"] = lat
            s["total_bytes"] += evt_bytes
        else:
            per_service[svc] = {
                "count": 1,
                "error_count": is_err,
                "total_latency_ms": lat,
                "max_latency_ms": lat,
                "total_bytes": evt_bytes,
            }
        status_counts[st] = status_counts.get(st, 0) + 1

    report = {
        "schema_version": 1,
        "total_lines": total_lines,
        "valid_events": valid_events,
        "invalid_lines": invalid_lines,
        "status_counts": status_counts,
        "services": per_service,
    }
    return json.dumps(report, ensure_ascii=False, separators=(",", ":"))


CORPUS: list[tuple[str, bytes]] = [
    (
        "multi_service_crlf_unicode",
        (
            '{"service":"auth","status":"ok","latency_ms":12,"bytes":256}\n'
            '{"service":"α-search","status":"error","latency_ms":145,"bytes":0}\r\n'
            '{"service":"auth","status":"timeout","latency_ms":500}\n'
            '{"service":"🚀-edge","status":"ok","latency_ms":7,"bytes":1024,"extra":"ignored-long-padding-crossing-64-byte-chunk-boundary-0123456789"}\n'
            '{"service":"α-search","status":"ok","latency_ms":20,"bytes":512}\n'
        ).encode("utf-8"),
    ),
    (
        "adversarial_dirty_stream",
        (
            "\n"
            "   \t  \r\n"
            '{"service":"api","status":"ok","latency_ms":0,"bytes":10}\n'
            "{not valid json\n"
            "[1, 2, 3]\n"
            '"just a string"\n'
            "null\n"
            '{"service":"","status":"ok","latency_ms":5}\n'
            '{"service":"api","status":"ok","latency_ms":-1}\n'
            '{"service":"api","status":"ok","latency_ms":1.5}\n'
            '{"service":"api","status":"ok","latency_ms":true}\n'
            '{"service":"api","status":"ok","latency_ms":10,"bytes":"bad"}\n'
            '{"service":"api","status":"ok","latency_ms":10,"bytes":-5}\n'
            '{"service":"api","status":"err","latency_ms":99,"latency_ms":42,"bytes":7}\n'
        ).encode("utf-8"),
    ),
    ("empty_input", b""),
]


def run_binary(binary: pathlib.Path, in_file: pathlib.Path, out_file: pathlib.Path, clean_env: bool = False):
    env = {"PATH": "/usr/bin:/bin"} if clean_env else None
    return subprocess.run(
        [str(binary), str(in_file), str(out_file)],
        capture_output=True,
        env=env,
        timeout=30,
    )


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: jsonl_metrics.py <debug-bin> <release-bin>", file=sys.stderr)
        return 2
    bins = [("debug", pathlib.Path(sys.argv[1])), ("release", pathlib.Path(sys.argv[2]))]
    cases = 0

    with tempfile.TemporaryDirectory() as td:
        tmp = pathlib.Path(td)
        for label, binary in bins:
            for name, payload in CORPUS:
                in_path = tmp / f"{label}_{name}.jsonl"
                out_path = tmp / f"{label}_{name}.out.json"
                in_path.write_bytes(payload)
                expected = oracle_aggregate(payload)
                proc = run_binary(binary, in_path, out_path)
                assert proc.returncode == 0, (label, name, proc.returncode, proc.stderr)
                assert proc.stderr == b"", (label, name, proc.stderr)
                stdout_str = proc.stdout.decode("utf-8")
                assert stdout_str == expected + "\n", (label, name, stdout_str, expected)
                file_str = out_path.read_text(encoding="utf-8")
                assert file_str == expected + "\n", (label, name, file_str, expected)
                cases += 1

        # Negative tests on release binary: missing file, bad UTF-8, bad argv
        rel = bins[1][1]
        missing_out = tmp / "missing.out.json"
        p_miss = run_binary(rel, tmp / "does_not_exist.jsonl", missing_out)
        assert p_miss.returncode == 1 and not missing_out.exists() and b"failed to read" in p_miss.stderr
        cases += 1

        bad_utf8 = tmp / "bad_utf8.jsonl"
        bad_utf8_out = tmp / "bad_utf8.out.json"
        bad_utf8.write_bytes(b'{"service":"ok"}\n\xff\xfe\n')
        p_utf8 = run_binary(rel, bad_utf8, bad_utf8_out)
        assert p_utf8.returncode == 1 and not bad_utf8_out.exists() and b"not valid UTF-8" in p_utf8.stderr
        cases += 1

        p_arg = subprocess.run([str(rel)], capture_output=True, timeout=30)
        assert p_arg.returncode == 2 and b"usage:" in p_arg.stderr
        cases += 1

        # Zero-Python clean-environment deployment check
        deploy_dir = tmp / "deploy_only"
        deploy_dir.mkdir()
        deployed_bin = deploy_dir / "jsonl_metrics"
        shutil.copy2(rel, deployed_bin)
        os.chmod(deployed_bin, 0o755)
        dep_in = deploy_dir / "events.jsonl"
        dep_out = deploy_dir / "summary.json"
        dep_in.write_bytes(CORPUS[0][1])
        p_dep = run_binary(deployed_bin, dep_in, dep_out, clean_env=True)
        expected0 = oracle_aggregate(CORPUS[0][1])
        assert p_dep.returncode == 0 and dep_out.read_text(encoding="utf-8") == expected0 + "\n"
        cases += 1

    print(f"JSONL_METRICS_CASES={cases}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
