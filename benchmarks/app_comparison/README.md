# Python-Role Application Comparison (`examples/asset_audit`)

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

This directory implements Phase 9 (`codexbell.phase-9.json`) local qualification
for `examples/asset_audit` as L001's first bounded Python-role comparison, without
changing compiler semantics, `examples/asset_audit`, or the separate fixed
six-family `benchmarks/runtime/` gate.

## Components

1. **Frozen Contract & Independent Python Reference (`l001-p09-app-reference`)**
   - `asset_audit_contract-v1.json`: freezes argument ordering, TSV/LF format,
     duplicate rows, whole-file buffering, exit statuses (0/1/2/101/102), RFC 9923
     non-cryptographic FNV-1a-64 vectors, and host-specific errno limits.
   - `asset_audit_reference.py`: standalone, independently authored Python 3 CLI
     implementing the exact same contract without touching inputs.
   - `report_oracle.py`: third independent TSV report parser and FNV-1a-64 oracle.
   - Suite: `bash tests/app_reference.sh` (`nonNative`).

2. **Whole-CLI Differential Corpus (`l001-p09-app-differential`)**
   - `differential_corpus-v1.json`: deterministic held-out ordinary-file corpus
     (empty, 1B, all 256 byte values, Unicode/space/tab/newline/control/leading-dash
     filenames, duplicates, missing/directory/empty-path errors, 64 KiB seeded data).
   - `differential.py`: builds `examples/asset_audit` in debug and release with the
     selected C backend, runs L001 debug, L001 release, and `asset_audit_reference.py`
     on identical bytes and ordered `argv`, validates all outputs with `report_oracle.py`,
     checks input immutability, and runs fault-injection checks.
   - Suite: `bash tests/app_differential.sh` (`selectedBackend`).

3. **Standalone Native Deployment Handoff (`l001-p09-app-deployment`)**
   - `schemas/app-deployment-manifest-v1.json` and `deployment.py`: packages ONLY
     the built native binary and versioned manifest into a clean directory (including
     paths with spaces), checks `ldd` dependencies for zero Python runtime libraries,
     executes with an empty `PATH` (no `python`/`python3`), and rejects missing,
     corrupted, or contaminated bundles.
   - Suite: `bash tests/app_deployment.sh` (`selectedBackend`).

4. **Fair Measurement Protocol & Validator (`l001-p09-app-measurement-contract`)**
   - `schemas/app-measurement-plan-v1.json`, `schemas/app-measurement-report-v1.json`,
     `measurement_plan-v1.json`, and `measurement_validator.py`: enforces alternating
     seeded run order, warmups/repeats, separate `setupMs`/`buildMs`/`startupMs`/`executionMs`
     buckets, mandatory oracle verification before timing, RSS vs. allocation labels,
     and strict rejection of fake real-measurement or speed-advantage claims.
   - Suite: `bash tests/app_measurement_contract.sh` (`nonNative`).

## Explicit Limitations

- Local Linux x86-64 GCC development evidence only; does not claim Windows support,
  Clang/LLD parity without a fresh parity run, stable public ABI, model training,
  or full Python ecosystem parity.
- FNV-1a-64 is non-cryptographic; numeric `IoError.code` / `errno` values are host-defined.
- Full application performance remains explicitly **unrun** pending an approved
  external Category-B (`B-APP`) verifier and controlled measurement host.
