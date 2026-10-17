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
Python 3, PyYAML, ripgrep, and Bubblewrap with working unprivileged namespaces.
CMake 3.20+ and Ninja support preset builds. Isolated benchmark tests fail
closed when their sandbox is unavailable; they never fall back to host execution.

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

The current update adds local-package source linking, explicit `--library`
analysis, opt-in v2 constant metadata/inspection, and checked constant edits.
See the [technical update](docs/technical-update.md) for commands and limits.

## Evidence and Limits

External results apply only to their recorded sources, target, tools and flags.
Historical [GCC CI](docs/evidence/clean-ci.md) and
[Windows](docs/evidence/windows-scope.md) evidence does not automatically verify
this updated revision. Windows remains required in the intended baseline; the
current capability report stays unsupported pending scoped verification and
resolution of the Windows MSVC versus Clang/LLD baseline toolchain question.
This update makes no new clean-checkout CI or Windows acceptance claim.

The agent harness includes local mock and isolation checks. Retained real-provider
experiments are separate from a new checkout; neither the draft study configuration
nor a mock run proves an AI-authoring advantage. Aggregate tests do not invoke paid
providers. Runtime measurements remain raw observations, not universal speed or
memory claims.

The portable [evidence index](docs/evidence/gates-v1.json) starts unrun for a
fresh checkout. Private raw records and workstation artifacts are not bundled;
run the documented gates to produce evidence for your own revision and host.
External capability fields say `consult_snapshot_evidence`, not an unqualified
pass. Legacy milestone, pending and local-GCC labels describe local verification
slices, not live external gate outcomes. Compilation and tests do not confer proof.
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
