# Linux Clang/LLD Parity

The historical local Linux x86-64 comparison passed with GCC 13.3 and
Clang/LLD 18.1.3: 57 suites and 3,266 cases per backend, 1,608 audited native
compilations per backend across 38 applicable suites, 132 debug/release matrix
executions, and 32 source-diagnostic comparisons. This was an uncommitted local
snapshot, not clean-checkout CI. Private raw records are not distributed.

Run `bash tests/external/clang-parity.sh` with GCC, Clang, LLD, a C++20 host
compiler, Bash, Python 3, PyYAML, and ripgrep installed. The gate snapshots
its source and runs every registered suite once through each native backend.
The default aggregate still uses GCC; `L001_TEST_CC=clang bash tests/all.sh`
selects Clang/LLD. Frontend C++ invariant tests use the host C++ compiler.
A Clang-built frontend or M0 probe alone is not backend parity evidence.

Native traces record actual argv, exit status, and generated-C hashes. Counts,
source hashes, and statuses must agree; Clang links must select LLD. The
Section 24 matrix separately compares raw output/status across debug/release
and both backends, including ownership and traps. Negative fixtures compare
diagnostic codes and byte spans. Missing tools, suites, or artifacts fail.

Generated C marks always-exiting trap helpers non-returning. Panic-only
scalar, Text, and record functions have counted `-Werror=return-type`
regressions. The repair preserves existing trap statuses without warning
suppression.

New runs retain source hashes, environment, versions, exact commands, logs,
native traces, raw comparisons, and binary hashes in local ignored workspaces.
The fresh-checkout index starts unrun; it is promoted only after that run's
evidence validates. Scope is the recorded source, host, target, and versions,
not Windows support, public ABI, benchmarks, formal proof, or whole-language
completion. Built-in capability snapshots remain conservative.
