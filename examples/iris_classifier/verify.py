# L001 - Created by RavenFrostStudios.
"""Numerical and CLI acceptance checks for the L001 Iris workload."""
import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile

from reference import SPECIES, fit_scale, load_rows, loss_and_predictions, normalize

ROOT = Path(__file__).resolve().parent
CSV = ROOT / "data/iris.csv"
DATA_SHA = "0fed2a99db77ec533a62dc66894d3ec6df3b58b6a8f3cf4a6b47e4086b7f97dc"
SCALARS = {"INITIAL_LOSS", "FINAL_LOSS", "TEST_LOSS"}
VECTORS = {"WEIGHT_GRAD": 12, "BIAS_GRAD": 3}


def run(args, status=0):
    proc = subprocess.run(args, capture_output=True, encoding="utf-8", timeout=30)
    assert proc.returncode == status, (args, proc.returncode, proc.stdout, proc.stderr)
    return proc.stdout if status == 0 else proc.stderr.strip()


def metrics(raw):
    lines = raw.splitlines()
    values = dict(line.split("=", 1) for line in lines)
    assert len(lines) == len(values)
    assert set(values) in (
        {"TEST_LOSS", "TEST_CORRECT", "TEST_ROWS", "PREDICTIONS"},
        SCALARS | set(VECTORS) | {"TEST_CORRECT", "TEST_ROWS", "PREDICTIONS"},
    )
    for key in values.keys() & SCALARS:
        values[key] = float(values[key])
        assert math.isfinite(values[key]) and values[key] >= 0, values
    for key in values.keys() & VECTORS.keys():
        vector = list(map(float, values[key].split(",")))
        assert len(vector) == VECTORS[key] and all(map(math.isfinite, vector)), key
        values[key] = vector
    for key in ("TEST_CORRECT", "TEST_ROWS"):
        values[key] = int(values[key])
    assert values["TEST_ROWS"] == 30 and 0 <= values["TEST_CORRECT"] <= 30
    values["PREDICTIONS"] = list(map(int, values["PREDICTIONS"].split(",")))
    assert len(values["PREDICTIONS"]) == 30 and set(values["PREDICTIONS"]) <= {0, 1, 2}
    return values


def equivalent(left, right):
    assert left.keys() == right.keys()
    for name, before in left.items():
        after = right[name]
        if name in SCALARS:
            assert math.isclose(before, after, rel_tol=1e-9, abs_tol=1e-9), (name, before, after)
        elif name in VECTORS:
            assert all(math.isclose(a, b, rel_tol=1e-9, abs_tol=1e-9)
                       for a, b in zip(before, after, strict=True)), (name, before, after)
        else:
            assert before == after, (name, before, after)


def project(binary, work, negatives):
    binary = [str(binary)]
    python = [sys.executable, str(ROOT / "reference.py")]
    assert hashlib.sha256(CSV.read_bytes()).hexdigest() == DATA_SHA
    training, testing = load_rows(CSV)
    assert Counter(y for _, y in training) == {0: 40, 1: 40, 2: 40}
    assert Counter(y for _, y in testing) == {0: 10, 1: 10, 2: 10}
    assert not {tuple(x) for x, _ in training}.intersection(tuple(x) for x, _ in testing)
    count = 1

    original, independent = work / "native.json", work / "reference.json"
    native = metrics(run([*binary, "train", CSV, original]))
    reference = metrics(run([*python, "train", CSV, independent]))
    equivalent(native, reference)
    assert native["FINAL_LOSS"] < native["INITIAL_LOSS"] * 0.2
    assert native["TEST_CORRECT"] >= 27
    assert native["TEST_CORRECT"] == sum(y == p for (_, y), p in zip(testing, native["PREDICTIONS"]))
    count += 1

    mean, spread = fit_scale(training)
    rows = [(normalize(x, mean, spread), y) for x, y in training]
    step = 1e-5
    for index, actual in enumerate(native["WEIGHT_GRAD"] + native["BIAS_GRAD"]):
        low, high = [0.0] * 15, [0.0] * 15
        low[index], high[index] = -step, step
        lower = loss_and_predictions(rows, low[:12], low[12:])[0]
        upper = loss_and_predictions(rows, high[:12], high[12:])[0]
        expected = (upper - lower) / (2 * step)
        assert math.isclose(actual, expected, rel_tol=1e-8, abs_tol=2e-9), (index, actual, expected)
        count += 1

    before = {k: v for k, v in native.items() if k.startswith("TEST_") or k == "PREDICTIONS"}
    for cmd, ckpt in [(binary, original), (python, original), (binary, independent), (python, independent)]:
        equivalent(before, metrics(run([*cmd, "eval", CSV, ckpt])))
        count += 1

    x, y = testing[0]
    measurements = [f"{a:.1f}" for a in x]
    for cmd, ckpt in [(binary, original), (python, original), (binary, independent), (python, independent)]:
        observed = run([*cmd, "predict", ckpt, *measurements]).strip()
        assert observed == SPECIES[y], observed
        count += 1

    changed = work / "changed-heldout.csv"
    lines = CSV.read_text().splitlines()
    lines[4] = "9.9,9.9,9.9,9.9,Iris-setosa"
    changed.write_text("\n".join(lines) + "\n")
    changed_weights = work / "changed-weights.json"
    changed_eval = metrics(run([*binary, "train", changed, changed_weights]))
    assert changed_weights.read_bytes() == original.read_bytes()
    assert abs(changed_eval["TEST_LOSS"] - native["TEST_LOSS"]) > 1e-6
    count += 1

    if negatives:
        path = work / "bad.csv"
        for sample, expected in [
            (b"x\n", "expected_150_rows"),
            (CSV.read_bytes().replace(b"5.1,3.5,1.4,0.2", b"NaN,3.5,1.4,0.2", 1), "invalid_measurement"),
            (CSV.read_bytes().replace(b"Iris-setosa", b"Iris-unknown", 1), "unknown_species"),
            (b"x" * 8193, "file_too_large"),
            (b"\xff", "invalid_utf8"),
        ]:
            path.write_bytes(sample)
            assert run([*binary, "train", path, work / "unused.json"], 1) == expected
            assert not (work / "unused.json").exists()
            count += 1

        assert run([*binary, "predict", original, "0.0", "3.5", "1.4", "0.2"], 1) == "invalid_measurement"
        count += 1
        valid = json.loads(original.read_bytes())
        path = work / "bad.json"
        for key, new, error in [
            ("format", "another-model", "checkpoint_format"),
            ("weights", [0.0], "checkpoint_shape"),
            ("bias", [0.0, False, 0.0], "checkpoint_number"),
            ("spread", [0.0] * 4, "checkpoint_scale"),
        ]:
            path.write_text(json.dumps({**valid, key: new}))
            assert run([*binary, "predict", path, *measurements], 1) == error
            count += 1
        path.write_text("{")
        assert run([*binary, "predict", path, *measurements], 1) == "checkpoint_json"
        count += 1
        prior = original.read_bytes()
        assert run([*binary, "train", CSV, original], 1) == "checkpoint_exists"
        assert original.read_bytes() == prior
        count += 1

    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--positive-only", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="l001-iris-verify-") as directory:
        cases = project(args.binary.resolve(), Path(directory), not args.positive_only)
    print(f"IRIS_CASES={cases}")


if __name__ == "__main__":
    main()
