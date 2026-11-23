# Backend-Neutral Model-Authoring Preparation Infrastructure (Phase 10)

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

This directory implements Phase 10 (`codexbell.phase-10.json`) local
model-authoring acceptance infrastructure—evidence schemas, exact rational
mathematical oracles, gradient-check policy validators, opaque checkpoint
provenance validators, a bounded 8-stage fixture workflow runner, and handoff
reconciliation.

**Scope boundary:** This is development-side preparation and validation
infrastructure only. It does **not** select a native tensor/autodiff backend,
implement L001 tensor types or foreign ownership, train a model, save/reload
real model weights, or run on a GPU. All real model capabilities remain
explicitly unsupported/unrun pending owner decisions `C01`–`C04` and
independently registered Category-B verifiers (`B-MODEL-CPU`, `B-MODEL-SAFETY`,
`B-MODEL-PLATFORMS`, `B-MODEL-GPU`, `B-MODEL-PERFORMANCE`).

## Components & Suites

| Item | Artifacts | Counted Suite (`nonNative`) |
| --- | --- | --- |
| `l001-p10-model-evidence-schema` | `schemas/model-evidence-v1.json`, `evidence_validator.py` | `bash tests/model_evidence_schema.sh` |
| `l001-p10-independent-oracle` | `rational_oracle.py`, `oracle_fixtures-v1.json` | `bash tests/model_independent_oracle.sh` |
| `l001-p10-gradient-check-protocol` | `gradient_check.py` | `bash tests/model_gradient_protocol.sh` |
| `l001-p10-checkpoint-receipts` | `schemas/checkpoint-receipt-v1.json`, `checkpoint_validator.py` | `bash tests/model_checkpoint_receipts.sh` |
| `l001-p10-workflow-fixture-runner` | `fixture_stage_helper.py`, `workflow_runner.py` | `bash tests/model_workflow_runner.sh` |
| `l001-p10-model-handoff` | `preparation-status-v1.json`, `handoff_validator.py` | `bash tests/model_handoff.sh` |

## Unresolved Decisions Blocking Real CPU Model Demonstration (`M01`–`M07`)

- **C01:** Select native tensor/autodiff backend, pinned version/distribution, CPU/Windows targets, dependency/license review, and offline deployment policy.
- **C02:** Approve minimal owned native resource and scoped buffer/ABI/error contract.
- **C03:** Select bounded demonstration model architecture, ops, dtype/shapes, data provenance/license, optimizer/hyperparameters/seeds, and held-out criteria.
- **C04:** Predeclare gradient/finite-difference tolerances, checkpoint reload contract, and register the external `B-MODEL-CPU` numerical verifier.
- **C05 / C06:** Baseline Windows MSVC vs. Clang/LLD scope and reviewed publication/CI approvals remain tracked separately from Phase 10.
