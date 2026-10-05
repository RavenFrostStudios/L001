# Runtime benchmark harness

`cases.json` defines deterministic, constrained inputs for all six Section 25.3
families: checked I64 accumulation, packed record traversal, in-place heapsort,
repeated Text concatenation, array growth/deep clone, and file parsing. Each
family has an explicit algorithm/data contract; `reference.py` computes the
expected output and its SHA-256 checksum. The file fixture's exact bytes and
checksum are recorded. Python's unbounded arithmetic is used only on these
bounded inputs, with I64 range checks in the reference calculation. Equivalent
L001/C++/Python implementations still require code and algorithm review before
any performance comparison.

The default command records the case plan without executing candidates:

```sh
python3 benchmarks/runtime/run.py --output /tmp/l001-runtime-plan
```

The offline protocol smoke runs six tiny cases through a fake candidate:

```sh
python3 benchmarks/runtime/run.py --output /tmp/l001-runtime-smoke \
  --implementation benchmarks/runtime/fake-implementation.json --execute \
  --case-ids accum_tiny,packed_tiny,heap_tiny,text_tiny,growth_tiny,file_tiny \
  --warmup 1 --repeats 2
```

An implementation JSON object must provide `name`, `language`,
`algorithm_revision`, `flags`, `version_argv`, `build_argv`, `run_argv`, and
`source_paths`. Commands are argv arrays, never shell strings. `{python}`,
`{repo}`, and `{output}` expand in command arguments. Empty `build_argv` means
no build is required; it is reported separately from timed runs. Version output
must be nonempty. The runner records the exact commands, version, flags, source
hashes, manifest hash, machine details, warmup/repeat counts, timeout, build
time, input/fixture checksums, and per-case median and max-minus-min spread.
Output directories must be new. Plans above 1,000 invocations are rejected.
The version probe runs after a successful build; a failed build retains its
build output/time and labels the version unavailable rather than running cases.

Each run command receives one UTF-8 JSON request on stdin:

```json
{"protocol_version":1,"case_id":"accum_tiny","workload":"checked_accumulation","input":{"n":9,"seed":7},"file_path":null}
```

It must emit one JSON object containing `protocol_version: 1` and `result`
equal to the reference result. A nonzero exit, timeout, malformed response,
or byte-distinct canonical result fails validation. The runner records an
observed checksum as well as the expected checksum; no measurement is accepted
as valid merely because the process exited zero. The fake candidate imports
the oracle solely to test protocol wiring and is **not** an independent
implementation or performance baseline.
File fixtures are rehashed after each run; a candidate that modifies its input
fails validation even if it printed the expected result.

`report.json` follows [runtime-benchmark-v1](../../schemas/runtime-benchmark-v1.json)
and contains only metadata, per-case validation status, descriptive timing
statistics, and empty claim arrays. `raw.json` follows
[runtime-raw-v1](../../schemas/runtime-raw-v1.json) and holds every warmup and
repeat's subprocess output, status, checksum, and wall-clock time. The smoke
does not measure RSS (`peak_rss_bytes` is null; memory method is explicit).
Both files say the full runtime/memory result is `unrun_separate_gate` until a
separate controlled measurement gate runs and reviews equivalent native
implementations, flags, data layouts, machine load, and memory instrumentation.
The current wall-clock samples include process startup and JSON transport, so
these local smoke times must not be used for speed ratios or optimization claims.

The separate [native measurement gate](../../docs/evidence/runtime-measurements.md)
does not use the fake adapter. It builds input-specialized L001 and checked C++
programs for every manifest case, validates both against this harness's
independent Python oracle, and retains pinned-CPU raw wall-time/RSS observations.
Its own report format and evidence record are distinct from the offline smoke
schemas above. It makes no speed or memory-advantage claim.
