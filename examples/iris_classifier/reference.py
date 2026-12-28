# L001 - Created by RavenFrostStudios.
"""Independent scalar CPython implementation of the Iris softmax classifier."""
import json
import math
from pathlib import Path
import re
import sys

SPECIES = ("Iris-setosa", "Iris-versicolor", "Iris-virginica")
FORMAT = "l001-iris-softmax-v1"
EPOCHS = 400
LR = 0.2


def read_small(path):
    try:
        with Path(path).open("rb") as stream:
            raw = stream.read(8193)
    except OSError as exc:
        raise ValueError("open_failed") from exc
    if len(raw) > 8192:
        raise ValueError("file_too_large")
    return raw.decode("utf-8")


def measurement(field):
    if not re.fullmatch(r"[0-9]\.[0-9]", field) or field == "0.0":
        raise ValueError("invalid_measurement")
    return float(field)


def load_rows(path):
    lines = read_small(path).strip().split("\n")
    if len(lines) != 150:
        raise ValueError("expected_150_rows")

    counts = [0] * 3
    training, testing = [], []
    for line in lines:
        fields = line.strip().split(",")
        if len(fields) != 5:
            raise ValueError("expected_five_columns")
        if fields[4] not in SPECIES:
            raise ValueError("unknown_species")
        y = SPECIES.index(fields[4])
        x = [measurement(item) for item in fields[:4]]
        partition = testing if counts[y] % 5 == 4 else training
        partition.append((x, y))
        counts[y] += 1
    if counts != [50, 50, 50]:
        raise ValueError("expected_50_per_species")
    return training, testing


def fit_scale(rows):
    cols = list(zip(*(features for features, _ in rows)))
    means = [sum(col) / len(rows) for col in cols]
    spreads = [
        math.sqrt(sum((x - mean) ** 2 for x in col) / len(rows))
        for col, mean in zip(cols, means)
    ]
    if min(spreads) <= 0:
        raise ValueError("constant_feature")
    return means, spreads


def normalize(x, mean, spread):
    return [(value - offset) / width for value, offset, width in zip(x, mean, spread)]


def logits(x, weights, bias):
    return [sum(x[j] * weights[j * 3 + k] for j in range(4)) + bias[k] for k in range(3)]


def loss_and_predictions(rows, weights, bias):
    loss, predictions = 0.0, []
    for x, y in rows:
        scores = logits(x, weights, bias)
        peak = max(scores)
        predictions.append(scores.index(peak))
        loss += math.log(sum(math.exp(v - peak) for v in scores)) - (scores[y] - peak)
    return loss / len(rows), predictions


def gradients(rows, weights, bias):
    dw, db = [0.0] * 12, [0.0] * 3
    inv_n = 1 / len(rows)
    for x, y in rows:
        scores = logits(x, weights, bias)
        peak = max(scores)
        exponentials = [math.exp(v - peak) for v in scores]
        total = sum(exponentials)
        for k, e in enumerate(exponentials):
            delta = (e / total - int(k == y)) * inv_n
            db[k] += delta
            for j, v in enumerate(x):
                dw[j * 3 + k] += v * delta
    return dw, db


def train(rows):
    weights, bias = [0.0] * 12, [0.0] * 3
    initial, _ = loss_and_predictions(rows, weights, bias)
    seed_dw, seed_db = gradients(rows, weights, bias)
    dw, db = seed_dw, seed_db
    for epoch in range(EPOCHS):
        if epoch:
            dw, db = gradients(rows, weights, bias)
        weights = [v - LR * d for v, d in zip(weights, dw)]
        bias = [v - LR * d for v, d in zip(bias, db)]
    final, _ = loss_and_predictions(rows, weights, bias)
    return weights, bias, initial, final, seed_dw, seed_db


def load(path):
    obj = json.loads(read_small(path))
    if not isinstance(obj, dict) or obj.get("format") != FORMAT:
        raise ValueError("checkpoint_format")
    for field, size in (("weights", 12), ("bias", 3), ("mean", 4), ("spread", 4)):
        v = obj.get(field)
        if not isinstance(v, list) or len(v) != size:
            raise ValueError("checkpoint_shape")
        if any(type(x) not in (int, float) or not math.isfinite(x) or abs(x) > 1000 for x in v):
            raise ValueError("checkpoint_number")
    if any(not 0.0001 <= x <= 10 for x in obj["spread"]):
        raise ValueError("checkpoint_scale")
    return obj


def print_eval(testing, model):
    rows = [(normalize(x, model["mean"], model["spread"]), y) for x, y in testing]
    loss, predictions = loss_and_predictions(rows, model["weights"], model["bias"])
    print(f"TEST_LOSS={loss:.17g}")
    print(f"TEST_CORRECT={sum(p == y for p, (_, y) in zip(predictions, rows))}")
    print(f"TEST_ROWS={len(rows)}")
    print("PREDICTIONS=" + ",".join(map(str, predictions)))


def main(args):
    usage = "usage: iris train|eval <csv> <checkpoint> | iris predict <checkpoint> <four measurements>"
    try:
        if len(args) == 3 and args[0] in ("train", "eval"):
            command, csv, path = args
            training, testing = load_rows(csv)
            if command == "train":
                mean, spread = fit_scale(training)
                rows = [(normalize(x, mean, spread), y) for x, y in training]
                w, b, initial, final, dw, db = train(rows)
                model = dict(format=FORMAT, weights=w, bias=b, mean=mean, spread=spread)
                with Path(path).open("x", encoding="utf-8") as stream:
                    json.dump(model, stream, allow_nan=False, separators=(",", ":"))
                print(f"INITIAL_LOSS={initial:.17g}")
                print(f"FINAL_LOSS={final:.17g}")
                print("WEIGHT_GRAD=" + ",".join(f"{v:.17g}" for v in dw))
                print("BIAS_GRAD=" + ",".join(f"{v:.17g}" for v in db))
            else:
                model = load(path)
            print_eval(testing, model)
        elif len(args) == 6 and args[0] == "predict":
            model = load(args[1])
            x = normalize([measurement(s) for s in args[2:]], model["mean"], model["spread"])
            scores = logits(x, model["weights"], model["bias"])
            print(SPECIES[scores.index(max(scores))])
        else:
            raise ValueError(usage)
    except (ValueError, OSError) as exc:
        print(exc, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
