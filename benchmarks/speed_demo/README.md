# L001 / Python speed demo

The two programs compute Levenshtein distance over the same deterministic
integer sequences using one dynamic-programming row (O(N^2) time, O(N) space).
They use the same update order, comparisons, and integer formulas. The runner
checks both programs against a separate full-table oracle on small inputs,
compares every measured result before retaining any timing, warms both, and
alternates measurement order. It records raw samples, source and binary hashes,
tool versions, commands, build time, and host details in `report.json`.

From the project root:

```sh
python3 benchmarks/speed_demo/run.py --size 4200 --warmup 1 --repeats 3
```

The default run builds the current C++ compiler, compiles the L001 program
through the GCC C17 backend in release mode, and runs both as separate
processes. It reports compiler and L001 program build times separately from
program execution. `--compiler PATH` reuses an existing compiler. The result
directory is unique under `build/`; `--output PATH` requires a new directory.

This tests one algorithm on one host, including process startup. Python's
arbitrary-size integers and L001's checked USize arithmetic are equivalent for
the accepted input range, but their runtimes and data representations differ.
The ratio is an observation, not a language-wide performance claim.
