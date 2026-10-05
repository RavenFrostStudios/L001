# Native runtime measurements

Status: **passed as local raw evidence**, with no performance or memory claims.
Run `bash tests/external/runtime-measurements.sh` to repeat the gate in a fresh
workspace. The operator-held record (not distributed) retains exact
commands, tool versions, exit statuses, artifact hashes, and the workspace
containing `runtime-results.json`, `runtime-raw.jsonl`, and an archive of the
native sources, binaries, generated C, fixtures, and per-run RSS files. Those
ignored workspace artifacts must be retained for later revalidation.

The gate covers all six Section 25.3 workload families through 13 manifest
cases. Each case runs an input-specialized L001 program and an independently
checked C++20 reference program. Their emitted results are parsed and compared
with the separate bounded Python oracle before any sample can pass. The C++
reference uses `__int128` range checks for I64 arithmetic; L001 uses its
checked numeric operations. File inputs are hashed before and after every run.

Each native binary has one warmup and three measured invocations: 104 raw
samples in the recorded run. The runner pins each build and run to one allowed
CPU using `taskset`, sets `LC_ALL=C`, records host CPU/platform and exact GCC,
G++, L001 compiler, GNU time, and taskset versions and flags, and stores build
time separately from run time. GNU time records per-process peak RSS in KiB.
Every invocation retains its command, wall time, RSS, status, output bytes,
and output checksum. The report's `claims` array is empty. CPU frequency,
system load, process startup, and allocator behavior are not controlled enough
for speed or memory-ratio claims; the numbers are raw observations only.

The old `benchmarks/runtime/run.py` fake-candidate smoke remains a protocol
test, not this gate. The external validator rejects its status/kind, missing
host or memory metadata, altered native sources, omitted cases or samples,
wrong output checksums, and modified file inputs. The compiler's older
capability field still says the separate runtime gate is unrun; phase-6
evidence reconciliation must update that machine report without turning these
raw observations into a performance claim.
