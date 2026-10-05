# L001

Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.

L001 is an experimental statically typed language implemented in C++20. Its
compiler emits C17 and uses an external native compiler and linker. The
implemented subset includes checked scalars, records and enums, owned Text
and Copy-element arrays, restricted borrows, modules, effects, I/O, and
compiler-aware inspection and editing. It is not a complete M0-M5 baseline,
a formal verifier, or a verified Windows toolchain.

## Build and Test

Linux x86-64 prerequisites: a C++20 compiler, GCC with C17 support, Bash,
Python 3, PyYAML, and ripgrep. CMake 3.20+ and Ninja support preset builds.

```sh
cmake --preset debug
cmake --build --preset debug
bash tests/all.sh
```

Without CMake:

```sh
mkdir -p build
bash tests/build_compiler.sh build/l001c
```

The complete aggregate defaults to GCC, requires every registered suite to
report a positive case count, and rejects missing or failed suites. With
Clang and LLD installed, `L001_TEST_CC=clang bash tests/all.sh` selects that
backend. See [setup and reproduction](docs/local-handoff.md).

## Run a Program

```sh
build/l001c check examples/m0_exit.l001
build/l001c build examples/m0_exit.l001 --cc gcc -o build/m0_exit
build/m0_exit
```

This example exits with status 43. `check` and `build` do not execute source
programs; `run` does. Generated C remains inspectable beside build artifacts.
The [language reference](docs/reference.md), [grammar](docs/grammar.ebnf),
[feature map](docs/feature-map.json), and [capability snapshot](schemas/capabilities-v1.json)
describe the supported subset. Parsing alone does not enable semantics.

## Evidence and Limits

The recorded local Linux GCC/Clang comparison passed 57 suites and 3,266 cases
per backend, plus 132 matrix executions and 32 diagnostic comparisons.
That operator-held result is not clean-checkout CI or another-platform proof.
The first real clean-checkout CI attempt failed on a missing ripgrep
prerequisite; the workflow repair still requires a successful committed run.
Windows remains in the intended baseline but unsupported as a verified target.
Paid-provider agent evaluations remain unrun. Runtime measurements are raw
observations, not a universal speed or memory claim.

The portable [evidence index](docs/evidence/gates-v1.json) starts unrun for a
fresh checkout. Private raw records and workstation artifacts are not bundled;
run the documented gates to produce evidence for your own revision and host.
The built-in capability snapshot is conservative and is not promoted by tests.
See [limitations](docs/limitations.md) and [evidence scope](docs/evidence/README.md).

The [technical baseline excerpt](RFS_AI_Language_Codex_Astra_Design_v0_1.md)
retains normative examples without private execution or delivery briefs.
[Conformance](docs/conformance.md), [differential testing](docs/differential-fuzz.md),
and the [technical decision log](docs/decisions/0001-m0.md) document the checks.
[Agent](benchmarks/agent/README.md) and [runtime](benchmarks/runtime/README.md)
harnesses have local mock tests separate from real evaluation.

## Attribution and Dependencies

[NOTICE](NOTICE) preserves project attribution, including source files,
fixtures, and generated-compiler identification. Third-party attribution is
listed in [dependency notices](docs/DEPENDENCIES.md). No open-source license
has been selected; attribution does not grant a license. `test`, `verify`,
`eval`, contracts, and general compile-time evaluation remain unsupported.
