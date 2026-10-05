# 0022: M2 local regression matrix

The registered `tests/m2_matrix.sh` suite is a local GCC debug/release gate for
the supported M2 slice. It counts positive executions, source-spanned negative
diagnostics, bounds/order traps, and exact Text/owned-value drop traces. It runs
through `bash tests/all.sh`. The suite does not run the separate comprehensive
sanitizer verifier. Existing per-feature sanitizer spot checks are useful but do
not satisfy M2 acceptance or justify a blanket leak-free claim.

## Section 24.2 traceability

Numbers refer to the approved design's required semantic regression list.
Every ownership/memory item in the implemented M2 slice has counted local
fixture evidence. Other rows distinguish prior local evidence from deferred
capabilities; a negative unsupported-feature fixture is not positive evidence
for a future feature.

| No. | Local evidence | Status |
| --- | --- | --- |
| 1-4 | `tests/integer.sh` | Counted M1 numeric trap/rule cases in both GCC profiles. |
| 5 | `tests/conditionals.sh` | Counted short-circuit cases in both profiles. |
| 6 | `m2_matrix/{argument_trap,order_trap}.l001`; `tests/records.sh` | Counted call and source-order record-field evaluation. |
| 7 | `m2_matrix/{empty_oob,full_oob}.l001`; `tests/array_runtime.sh` | Counted bounds traps; memory-safety confidence awaits the sanitizer gate. |
| 8 | `m2_matrix/array_paths.l001` | Counted empty, growth, capacity, deep-clone, and loop preservation in both profiles. |
| 9 | `m2_matrix/text_paths.l001` | Counted Unicode/NUL length, clone, move through call/return, and byte-exact drops in both profiles. |
| 10 | `tests/filesystem.sh` | M3 local file round-trip, invalid-path, and UTF-8 decoding cases are counted; this is not M2 sanitizer evidence. |
| 11 | `m2_matrix/branch_join_move.l001` | Counted source-spanned rejection. |
| 12 | `m2_matrix/loop_carried_move.l001` | Counted source-spanned rejection. |
| 13 | `m2_matrix/{alias_direct,alias_later,move_after_borrow,reallocate_after_borrow}.l001` | Counted alias and late invalidation rejections; `borrow_paths.l001` covers legal forwarding. |
| 14 | `m2_matrix/owned_paths.l001`; `tests/cleanup.sh` | Counted owned record call/return transfer and exact drops across branches. |
| 15 | `m2_matrix/error_paths.l001`; `tests/question_mark.sh` | Counted exact cleanup on early `Err` and successful loop paths. |
| 16 | `m2_matrix/owned_paths.l001`; `tests/question_mark.sh` | Counted exhaustive consuming enum match, selected transfer, and unused payload drop. |
| 17 | `tests/modules.sh`; `tests/effects.sh`; `tests/module_backend.sh` | Local GCC cross-module calls and effect checks pass; Clang/LLD parity is pending. |
| 18 | `tests/m2_matrix.sh`; `tests/all.sh` | Defined outputs, source-line traps, and drop traces agree in GCC debug/release for the local M2 matrix. |
| 19 | None | Versioned editing is M4; stale-edit regression is pending. |
| 20 | `m2_matrix/{unsupported_contract,unsupported_test}.l001` | Counted rejection before C emission; no verification success is claimed. |

The additional M2 negatives in `m2_matrix/` cover partial record moves, borrow
escape, Result error-type mismatch, accidental Result discard, nonexhaustive
owned enum match, and rejected `Array<Text>`. These remain conservative baseline
restrictions. The design's `std.array.sort` example now runs for I64/U64 arrays
only (decision 0030); local `std.fs.read_text` and byte/Text file I/O are
supported under the restrictions in decision 0033.

M2 verification status is `local_gcc_debug_release_matrix_passed_sanitizer_gate_pending`.
The separate sanitizer gate must inspect generated programs and compiler/runtime
ownership paths before M2 can be marked accepted. Clang/LLD parity and M3/M4
evidence are separate gates as well.

## Later local sanitizer evidence

On 2026-09-27, `tests/external/m2-sanitizers.sh` passed the separate local GCC
generated-program gate: 40 Section 24 matrix cases and 132 ASan/UBSan
debug/optimized executions over 33 ownership, Text, Array, cleanup, and
Result fixtures. The [gate record](../evidence/m2-sanitizers.md) retains raw
logs and hashes. The compiler's historical capability status above has not
yet been reconciled; this result does not establish Clang/LLD, Windows,
clean-checkout CI, or formal memory-safety proof.
