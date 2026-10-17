# Compiler and Tooling Update

L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.

## Local Packages

Manifest-driven commands resolve source from declared local dependencies,
including each dependency's own declared dependencies. Imports retain fully
qualified, collision-checked module names and direct-dependency visibility.
There are no dependency aliases, re-exports or network resolution. Native
inputs and content hashes participate in build and invalidation decisions.
Source-file commands remain source-tree-only; use a project path for packages.

```sh
build/l001c check examples/local_packages/app
build/l001c build examples/local_packages/app --cc gcc -o build/package_demo
build/package_demo
```

## Library Analysis

`--library` permits analysis without an entry `main` for `check`, `inspect`,
`edit`, and HIR/MIR emission. It checks the reachable import graph, not every
unimported source file. Native static/shared library output is not implemented;
`build`, `run`, and C emission reject library mode. Executable checks still
require `fn main() -> I32`, and caches distinguish the two modes.

```sh
build/l001c check examples/local_packages/stats --library
build/l001c inspect symbol stats.summarize examples/local_packages/stats --library --json
```

## Constant Tools

Default metadata/inspection version 1 remains unchanged. Explicit
`--metadata-version 2` exposes checked scalar constants, typed value strings,
source identity, and initializer/interface hashes. Existing declaration edits
support constants with the same preview, stale-hash, recheck and atomic-write
requirements. This does not enable function calls in constant evaluation,
owned constants, a general evaluator or proof. V2 interface hashes are a tooling
view, not a public ABI or new cache domain.

```sh
build/l001c check examples/constant_tools --dump-metadata --metadata-version 2
build/l001c inspect symbol limits.LIMIT examples/constant_tools --metadata-version 2 --json
```

Checked constant arithmetic now diagnoses signed-minimum division/remainder
overflow at the declared width. F32 constants preserve the specified rounding
behavior, including signed zero. Runtime arithmetic remains checked in release.

## Evidence and Isolation

`bash tests/all.sh` runs every explicitly registered suite with positive counts,
including M0. Per-suite durations are local wall-time observations, not runtime
benchmarks or model-generation measurements. Larger complete runs may exceed
an operator's shorter timeout; an interrupted run is never a pass.

`tests/external/local_suite.py` creates and validates source-bound complete GCC
receipts. `tests/external/reconcile.sh` validates an operator-supplied evidence
inventory and fails readiness for missing or stale required evidence. A fresh
checkout does not include private reports, credentials or a completed inventory.
Audit-only blocked mode is not a passing evidence gate.

The Linux agent fixtures require Bubblewrap and functioning user namespaces.
The probe uses a real temporary host-only sentinel, not an actual credential
file. Native executions have no host-execution fallback. The published CI
verifier requires the strict retained-CI validation path; it does not dispatch
to a private operator adapter based on a local file's presence.

All provider runs require explicit choice, credentials, spending and sharing
approval. The draft multi-file study configuration is preparation, not completed
provider evidence. The standalone [benchmark reference](../benchmarks/agent/public-reference.md)
contains language rules rather than hidden acceptance solutions.

Historical external passes remain revision-specific. A Linux run is not Windows
evidence, a compile probe is not platform support, a sanitized compiler build is
not generated-program ownership coverage, and raw samples are not performance
claims. Windows remains required; no self-hosted compiler, custom linker,
formal solver, stable ABI or complete-baseline claim is introduced.
