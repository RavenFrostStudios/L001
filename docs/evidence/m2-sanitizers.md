# M2 generated-program sanitizer gate

Status: **passed locally on Linux x86-64/WSL with GCC**. Run
`bash tests/external/m2-sanitizers.sh` to create a fresh workspace and validate
the recorded evidence. The operator-held gate record (not distributed)
contains tool versions, the exact command, environment, exit status, and hashes
of the compiler, raw logs, and results. Its artifact paths remain in the local
ignored `build/external-m2-sanitizers/` workspace and must be retained for
revalidation.

The gate first runs `tests/m2_matrix.sh`, including its negative source cases,
and requires a positive case count (40 in the recorded run). It then emits C
from 33 positive/trapping fixtures covering the Section 24 matrix, cleanup,
Text, Array, and Result paths. Each generated C program is compiled and run
with GCC ASan and UBSan separately at `-O0` and `-O2`: 132 counted executions.
Exact expected status, stdout, and byte-for-byte stderr are checked. Expected
L001 trap status 101 is accepted only with its exact source-line message;
sanitizer reports, wrong drop traces, missing runtime support, or skipped cases
fail the gate. The retained JSONL log contains every compile and run command,
status, and raw output; the results JSON records per-case source, generated-C,
and binary hashes.

This is generated-program ownership evidence, not the CMake sanitized compiler
build, Clang/LLD parity, Windows support, a proof of memory safety, or a
clean-checkout CI run. The compiler's older built-in capability label still
reports this gate as pending; phase-6 reconciliation must update that machine
report only after checking the evidence and scope.
