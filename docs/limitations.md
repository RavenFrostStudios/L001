# Current Limitations and Evidence

This is an experimental implementation, not an M0-M5 baseline-complete claim.
The [capability report](../schemas/capabilities-v1.json) lists implemented and
unsupported subsets; [reference.md](reference.md) gives their semantics.
Parsing can precede support, but unsupported constructs fail before emission.
There is no solver, formal proof, or general compile-time evaluator.

The `0.1.0-m1` version remains a build/cache identifier, not milestone proof.
The built-in verification fields are conservative snapshots. A fresh
checkout's [evidence index](evidence/gates-v1.json) starts unrun; private
operator-held artifacts are not distributed or represented as checkout passes.

| Area | Evidence and Boundary |
| --- | --- |
| Linux GCC | The full local aggregate passed 57 suites and 3,266 cases on the recorded snapshot. It is not clean-checkout CI. |
| Clang/LLD | Local Linux x86-64 parity passed with GCC 13.3 and Clang/LLD 18.1.3, including 132 matrix executions and 32 diagnostic comparisons. See [parity scope](evidence/clang-parity.md). Other targets and versions are not established. |
| Sanitizers | The separate local GCC generated-program gate passed 132 ASan/UBSan executions over 33 fixtures and 40 matrix cases. See [sanitizer scope](evidence/m2-sanitizers.md); this is not universal memory-safety proof. |
| Windows | Included in the intended baseline but unsupported as a verified target. A local 23-case probe does not establish full support. See [scope](evidence/windows-scope.md). |
| Clean-checkout CI | The first real run failed because ripgrep was absent. The prerequisite repair requires a successful committed rerun. See [CI verification](evidence/clean-ci.md). |
| Agent evaluation | Fake-adapter cases pass; paid-provider tasks and comparative agent studies remain unrun. Acceptance separation is not a security sandbox. |
| Runtime measurements | Local checked L001/C++ samples cover six families, 13 cases, and 104 raw samples. See [measurement scope](evidence/runtime-measurements.md). No speed or memory advantage is established. |
| CMake | Local GCC debug, release, and sanitized compiler preset builds passed. These do not replace generated-program sanitizer or CI gates. |

Restrictions include Copy-only array elements, no stable or floating array
sort, no cross-package dependency source linking, restricted trusted C FFI,
conservative borrow overlap, target-private layouts, and no Windows ABI claim.
M6 contracts, attached tests, compile-time execution, solver integration,
richer containers, and direct LLVM remain separate proposals.
See [dependency notices](DEPENDENCIES.md) and [setup](local-handoff.md).
