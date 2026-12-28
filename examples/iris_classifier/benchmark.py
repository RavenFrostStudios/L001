# L001 - Created by RavenFrostStudios.
"""Measure validated Iris train/eval/predict pipelines on a pinned Linux CPU."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import statistics
import subprocess
import sys
import time

from verify import CSV, DATA_SHA, equivalent, metrics

ROOT = Path(__file__).resolve().parent
PROMPT = ("5.1", "3.5", "1.4", "0.2")
TIME = Path("/usr/bin/time")


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def measured(command, rss_path, env):
    argv = [str(arg) for arg in command]
    start = time.perf_counter_ns()
    proc = subprocess.run(
        [TIME, "-f", "%M", "-o", rss_path, "--", *argv],
        capture_output=True, encoding="utf-8", env=env, timeout=120, check=True,
    )
    elapsed = time.perf_counter_ns() - start
    return proc.stdout, dict(command=argv, elapsed_ns=elapsed, peak_rss_kib=int(rss_path.read_text()))


def pipeline(command, out, env):
    out.mkdir()
    checkpoint = out / "weights.json"
    stages = (
        ("train", CSV, checkpoint),
        ("eval", CSV, checkpoint),
        ("predict", checkpoint, *PROMPT),
    )
    checked, elapsed, rss = [], [], []
    for stage in stages:
        name = stage[0]
        stdout, info = measured([*command, *stage], out / f"{name}.rss", env)
        (out / f"{name}.stdout").write_text(stdout, encoding="utf-8")
        checked.append(metrics(stdout) if name != "predict" else stdout.strip())
        elapsed.append(info)
        rss.append(info["peak_rss_kib"])
    training, evaluation, prediction = checked
    heldout = {key: value for key, value in training.items()
               if key.startswith("TEST_") or key == "PREDICTIONS"}
    equivalent(heldout, evaluation)
    assert training["TEST_CORRECT"] >= 27
    assert prediction == "Iris-setosa"
    return checked, dict(elapsed_ns=sum(i["elapsed_ns"] for i in elapsed),
                         peak_rss_kib=max(rss), stages=elapsed, checkpoint_sha256=sha(checkpoint))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("output", type=Path, help="a new directory for raw measurements")
    parser.add_argument("--repeats", type=int, default=7, choices=range(3, 51), metavar="3..50")
    args = parser.parse_args()
    if platform.system() != "Linux" or not TIME.is_file():
        parser.error("Linux and GNU /usr/bin/time are required")
    assert sha(CSV) == DATA_SHA
    cpu = min(os.sched_getaffinity(0))
    os.sched_setaffinity(0, {cpu})
    env = dict(os.environ, LC_ALL="C", PYTHONDONTWRITEBYTECODE="1")
    output = args.output.resolve()
    output.mkdir()
    compiler = args.compiler.resolve()
    binary = output / "iris"
    gcc = shutil.which("gcc")
    if gcc is None:
        parser.error("gcc is required")
    build_stdout, build = measured(
        [compiler, "build", ROOT, "--cc", gcc, "--release", "--tensor-backend", "cpu", "-o", binary],
        output / "build.rss", env,
    )
    (output / "build.stdout").write_text(build_stdout, encoding="utf-8")
    build["binary_sha256"] = sha(binary)
    build["binary_bytes"] = binary.stat().st_size
    build["metadata"] = json.loads(binary.with_suffix(".build.json").read_text())

    build_commands = {"l001": [binary], "python": [sys.executable, ROOT / "reference.py"]}
    samples = {name: [] for name in build_commands}
    warmups = {}
    for index in range(args.repeats + 1):
        order = ("l001", "python") if index % 2 == 0 else ("python", "l001")
        outcomes = {}
        for name in order:
            prefix = "warmup" if index == 0 else f"run-{index:02d}"
            checked, sample = pipeline(build_commands[name], output / f"{prefix}-{name}", env)
            outcomes[name] = checked
            if index == 0:
                warmups[name] = sample
            else:
                samples[name].append(sample)
        for l001, python in zip(outcomes["l001"][:2], outcomes["python"][:2]):
            equivalent(l001, python)
        assert outcomes["l001"][2] == outcomes["python"][2]

    summary = {name: {
        "median_ms": statistics.median(r["elapsed_ns"] / 1e6 for r in rows),
        "range_ms": [min(r["elapsed_ns"] / 1e6 for r in rows),
                     max(r["elapsed_ns"] / 1e6 for r in rows)],
        "median_peak_rss_kib": statistics.median(r["peak_rss_kib"] for r in rows),
    } for name, rows in samples.items()}
    cpu_description = next((line.split(":", 1)[1].strip()
                            for line in Path("/proc/cpuinfo").read_text().splitlines()
                            if line.startswith("model name")), "unknown")
    report = {
        "workload": "Iris F64 scalar softmax, 400 SGD steps, checkpoint, held-out eval, one prediction",
        "source_sha256": {p.relative_to(ROOT).as_posix(): sha(p)
                          for p in sorted([*ROOT.glob("*.py"), *ROOT.glob("src/*.l001"), ROOT / "l001.toml"])},
        "data_sha256": DATA_SHA, "compiler_sha256": sha(compiler),
        "versions": {"gcc": subprocess.check_output([gcc, "-dumpfullversion"], text=True).strip(),
                     "python": sys.version, "system": platform.platform(), "cpu": cpu_description},
        "cpu_affinity": [cpu], "load_average_at_finish": os.getloadavg(), "repeats": args.repeats,
        "timing": "sum of three subprocess wall times, includes launch and checkpoint I/O",
        "memory": "maximum stage peak RSS in KiB via GNU time %M, separate sequential processes",
        "build": build, "warmups": warmups, "samples": samples, "summary": summary,
        "heldout": outcomes["l001"][1], "prediction": outcomes["l001"][2],
    }
    (output / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
