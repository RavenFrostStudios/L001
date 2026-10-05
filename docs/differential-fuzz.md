# Local Differential and Malformed-Source Smoke

`tests/differential_fuzz.sh` is a deterministic M5 development smoke, not a
claim that the full language baseline is complete. It builds the current
compiler, runs [the bounded harness](../tests/differential_fuzz.py), and
registers one positive `L001_CASES` count in `tests/all.sh`.

The scalar reference is implemented with Python's unbounded integers. For
I8/I16/I32/I64, U8/U16/U32/U64, and the current 64-bit USize target model, it
performs explicit range checks for checked `+ - * / %` and negation, unsigned
bitwise/shift rules, and named wrapping operations. Signed division truncates
toward zero; remainder is computed as `a - quotient*b`. The reference never
performs an overflowing C++ arithmetic operation. Pure oracle assertions
include signed min/-1, negative quotient/remainder, U64 max+1, unsigned
underflow, wrapping, and shift boundaries. Two F32/F64 generated cases use
small exactly representable dyadic rationals with a Python `Fraction` oracle;
they do not claim exhaustive floating-point differential coverage.

Fixed cases are combined with two generated well-typed programs per seed:
`104729`, `65537`, `20260927`, `314159`, `271828`, and `8675309`. Each
program uses typed locals and a helper function, compiles under GCC debug and
release, and must produce the same exit status and stdout/stderr in both.
The oracle independently predicts a decimal stdout value or the language's
status-101 trap. A release-only mismatch is a failure even if one profile
agrees with the oracle. This compares defined behavior, not raw native C
artifacts or cross-toolchain parity.

Malformed probes use seeds `2631` and `48879`, twelve cases each. Every input
begins with an invalid function header and then adds seeded token-like or
invalid UTF-8 bytes. The harness requires a source diagnostic, valid JSON,
bounded half-open byte spans, and at most 20 errors; success, internal errors,
or a hang fail. Limits are 2048 source bytes, 65536 bytes per output stream,
3 seconds for a source check, 12 seconds for a native build, and 2 seconds for
a generated program. A failure reducer is bounded to eight attempts.

On a real mismatch, timeout, or output-limit breach, the harness writes the
original input, a reduced reproducer, and JSON observations/limits under
`tests/failures/differential/` without overwriting existing artifacts. Set
`L001_FUZZ_FAILURE_DIR` to direct these files elsewhere. The smoke prints
`DIFFERENTIAL_CASES`, `MALFORMED_CASES`, `TIMEOUTS`, elapsed milliseconds,
and `L001_CASES`. A nonzero timeout fails; zero is reported explicitly.

The suite also injects two *observed-result* faults: a wrong oracle result
for a known signed-division case and a fabricated parser acceptance of known
malformed input. It requires both detectors to fire and verifies that each
retained self-test reproducer is shorter than its original. These injected
commands exit nonzero; the wrapper counts them only after inspecting the
artifacts in its temporary directory. This tests the gate's
fail-closed behavior; it does not modify the production compiler or prove it
free of other parser/oracle bugs.

## Reproduce

From the project root:

```sh
L001_TEST_CC=gcc bash tests/differential_fuzz.sh
L001_TEST_CC=gcc bash tests/all.sh
```

To run the harness directly and retain any failure in a chosen directory:

```sh
bash tests/build_compiler.sh /tmp/l001-diff-c
python3 tests/differential_fuzz.py --compiler /tmp/l001-diff-c \
  --work /tmp/l001-diff-work --failure-dir /tmp/l001-diff-failures --mode smoke
```

The fixed seeds and a failure artifact's case name reproduce the same source.
For an artifact involving malformed UTF-8, use byte-preserving tools; a text
editor may alter the reproducer. [Decision 0046](decisions/0046-differential-fuzz.md)
records the conservative scope. Clang/LLD parity, long-running fuzz campaigns,
coverage guidance, benchmark evidence, and full M5 acceptance remain separate.
