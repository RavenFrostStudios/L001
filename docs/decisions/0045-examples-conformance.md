# Decision 0045: Executable Design Examples

Section 6 of the approved design is normative. Its five code fences are kept
verbatim in `tests/fixtures/conformance`; a source-extraction check fails if
they drift. Scalar, array, and error examples are complete source files.
Record and enum code fences lack the required module declaration and `main`,
so their fixtures add only a module prelude and test harness. No normative
operation was replaced or reinterpreted, and no semantic deviation is needed.

Imported snippets run as manifest projects because the loose single-file
compatibility path intentionally rejects imports. The filesystem snippet
uses its original relative `input.txt`: the gate creates a three-byte file
for the success branch and removes it for the ENOENT branch. This isolates
host state without changing source. The error code expectation is explicitly
for the current Linux target.

Independent positive programs and one negative program per example family
make the gate broader than literal source reproduction. Negative checks assert
diagnostic code and half-open source bytes, then require `emit` to fail before
C output. Debug and release GCC runs must agree on each defined result. This
is executable conformance evidence for the supported subset, not Clang/LLD
parity or proof of all normative design examples outside Section 6.

Reproduction commands and expected results are in
[conformance.md](../conformance.md). The suite is registered in
`tests/all.sh` and reports a positive `L001_CASES` count.
