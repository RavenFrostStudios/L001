# Section 6 Example Conformance

This gate turns the five normative snippets in the
[approved design, Section 6](../RFS_AI_Language_Codex_Astra_Design_v0_1.md)
into counted GCC debug/release programs. `tests/conformance_design.py` checks
that each original snippet remains byte-for-byte present in its fixture. The
scalar, array, and error fixtures are the complete snippets unchanged. The
record and enum snippets lacked a file-level `module` and an entry function;
their fixtures prepend `module app;` and append a `main` harness while leaving
the normative snippet unchanged. These are standalone execution scaffolds,
not changes to its semantic rules. No normative example needs an approved
semantic deviation. [Decision 0045](decisions/0045-examples-conformance.md)
records this boundary.

| Design example | Executable fixture | Expected result in debug and release |
| --- | --- | --- |
| 6.1 Scalar `clamp` | [scalar.l001](../tests/fixtures/conformance/scalar.l001) | exit 0, stdout `100` plus LF |
| 6.2 Copy `Player` record | [record.l001](../tests/fixtures/conformance/record.l001) | exit 0, no output; harness checks damage and armor |
| 6.3 Array sort and total | [array.l001](../tests/fixtures/conformance/array.l001) | exit 0, no output; total is 19 |
| 6.4 Recoverable file error | [error.l001](../tests/fixtures/conformance/error.l001) | with three-byte `input.txt`: exit 0, stdout `3` plus LF; without file: exit 1, stdout host ENOENT (`2` on this Linux target) plus LF |
| 6.5 `SearchOutcome` enum and const | [enum.l001](../tests/fixtures/conformance/enum.l001) | exit 0, no output; harness checks Found and Missing |

The independent [numeric/control-flow](../tests/fixtures/conformance/independent_numeric.l001)
and [aggregate](../tests/fixtures/conformance/independent_aggregate.l001)
programs also exit 0 in both profiles. They guard against a fixture being
valid only because it copies the exact design source.

The five negative programs check the corresponding rejected boundary before
C emission. The suite validates diagnostics-v1 JSON, exact code, category,
line/column, and the end-exclusive source-byte slice named below.

| Negative fixture | Required code | Exact spanned source |
| --- | --- | --- |
| [negative_scalar.l001](../tests/fixtures/conformance/negative_scalar.l001) | `L001-TYPE-001` | `1` in a Bool condition |
| [negative_record.l001](../tests/fixtures/conformance/negative_record.l001) | `L001-CHECK-001` | `Player { health: 10 }` missing `armor` |
| [negative_array.l001](../tests/fixtures/conformance/negative_array.l001) | `L001-OWN-001` | `Array` with stored borrow element (`Array<&Text>`) |
| [negative_error.l001](../tests/fixtures/conformance/negative_error.l001) | `L001-CHECK-001` | `outcome()` discarded Result |
| [negative_enum.l001](../tests/fixtures/conformance/negative_enum.l001) | `L001-CHECK-001` | entire nonexhaustive `match choice { ... }` |

## Reproduce

From the repository root, run the focused counted gate or the entire local
GCC fallback aggregate:

```sh
L001_TEST_CC=gcc bash tests/conformance.sh
L001_TEST_CC=gcc bash tests/all.sh
```

The focused gate stages each source in a temporary `l001.toml` project so
standard-library imports use the project module loader, builds both profiles
with `--cc gcc`, executes the binaries, and checks negative diagnostics. A
loose single-file invocation still follows the M0 compatibility path and is
not the reproduction path for imported examples.

For a single imported example, this reproduces the array case without changing
repository files:

```sh
bash tests/build_compiler.sh /tmp/l001-conformance-c
p="$(mktemp -d)"
mkdir -p "$p/src"
cp tests/fixtures/conformance/array.l001 "$p/src/main.l001"
printf '[project]\nname = "conformance"\nlanguage = "0.1"\nentry = "src/main.l001"\n' > "$p/l001.toml"
/tmp/l001-conformance-c build "$p" -o "$p/array" --cc gcc
"$p/array"
```

To inspect a coded rejection and its JSON byte span directly:

```sh
/tmp/l001-conformance-c check tests/fixtures/conformance/negative_record.l001 --diagnostics json
```

The expected negative command status is 1. Local GCC results do not establish
Clang/LLD parity, full M5 evaluation, or proof of the language.
