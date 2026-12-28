# Iris classification in L001

Created by RavenFrostStudios.

The example validates local rows, prepares a stratified split, trains an F64
softmax classifier, evaluates on held-out rows, saves a JSON checkpoint and
reloads it for inference. The compiled executable runs all three commands
without Python. The development-side verifier rebuilds the reference in
standard-library CPython and compares it with L001.

## Data and model

`data/iris.csv` is the unmodified `bezdekIris.data` from the UCI Iris dataset.
It contains 150 rows with four flower measurements in centimeters and a class
label. The loader accepts five unquoted columns, four positive measurements in
the dataset's one-decimal format, exactly 50 rows per class and valid UTF-8.
It reads at most 8,193 bytes and refuses files over 8 KiB. This loader is
specific to the dataset's column format.

Each fifth occurrence of a species goes into the held-out set. The split
gives 120 training and 30 held-out rows, evenly distributed by class. The
verifier checks that no measurement vector occurs in both partitions. Scaling
uses the population mean and standard deviation of the training rows. A
regression changes a held-out example and verifies that the resulting
checkpoint bytes are identical.

The model uses one dense layer with four inputs and three logits. It starts
with zero weights and bias and runs 400 full-batch F64 SGD updates with a
learning rate of 0.2. The acceptance check requires decreasing training loss,
at least 27 correct held-out predictions and agreement with an independent
Python implementation. The checker also compares all 15 initial gradients
against central differences, using a step of `1e-5`, relative tolerance
`1e-8` and absolute tolerance `2e-9`.

Fisher, R. (1936). *Iris* [Dataset]. UCI Machine Learning
Repository. Licensed under CC BY 4.0. SHA-256 of the bundled bytes
`0fed2a99db77ec533a62dc66894d3ec6df3b58b6a8f3cf4a6b47e4086b7f97dc`.
[Dataset and attribution](https://doi.org/10.24432/C56C76) · [License](https://creativecommons.org/licenses/by/4.0/)

## Run it

From the repository root, use a fresh directory and the local compiler.

```bash
mkdir -p build/iris
run="$(mktemp -d "$PWD/build/iris/demo-XXXXXXXX")"
data=examples/iris_classifier/data/iris.csv
build/l001c build examples/iris_classifier --cc gcc --release --tensor-backend cpu -o "$run/iris"
"$run/iris" train "$data" "$run/weights.json"
"$run/iris" eval "$data" "$run/weights.json"
"$run/iris" predict "$run/weights.json" 5.1 3.5 1.4 0.2
python3 examples/iris_classifier/verify.py "$run/iris"
```

The checkpoint stores a format version, a 4×3 weight matrix in row-major
order, three biases, four scaling means and four spreads. The loader checks
the version, lengths, numeric values and spread bounds before building the
tensors. The example expects one writer and a fresh output path. It refuses
an existing file, and the filesystem writer can leave a partial file if
writing fails. Treat checkpoints as local artifacts and retain their hashes
if using them for reproducibility. Both implementations read checkpoints
emitted by either writer. The deployed inference path needs the compiled
binary, the checkpoint and the four measurements.

The local model suite runs the acceptance checks in debug and release. Where
the toolchain supplies ASan and UBSan it also exercises the positive workflow
with sanitized generated programs.

## Measure it

The benchmark requires Linux, GNU time, GCC and Python 3. From the repository
root, choose a new output directory under an existing parent.

```bash
mkdir -p build/iris
run="$(mktemp -d "$PWD/build/iris/bench-XXXXXXXX")"
python3 examples/iris_classifier/benchmark.py build/l001c "$run/results" --repeats 7
```

The benchmark pins one logical CPU, warms each implementation once and
alternates their order across timed pairs. Each sample uses a new checkpoint,
runs training with evaluation, reloads for a second evaluation, then reloads
for a one-row prediction. It verifies matching losses within `1e-9`,
matching predictions and successful reloads before reporting results.
The report retains every stage's wall time, command, peak process RSS in
KiB, model hash, source hashes, versions and host. Native build time is
recorded separately. The comparison measures this specific small workflow
against scalar standard-library CPython on the recorded Linux host.
