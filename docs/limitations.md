# Current Limitations and Evidence

This is an experimental implementation, not an M0-M5 baseline-complete claim.
The [capability report](../schemas/capabilities-v1.json) lists implemented and
unsupported subsets; [reference.md](reference.md) gives their semantics.
Parsing can precede support, but unsupported constructs fail before emission.
There is no solver, formal proof, or general compile-time evaluator.

The `0.1.0-m1` version remains a build/cache identifier, not milestone proof.
The built-in verification fields are conservative snapshots; external fields
refer to snapshot evidence rather than embedding live pass labels. A fresh
checkout's [evidence index](evidence/gates-v1.json) starts unrun; private
operator-held artifacts are not distributed or represented as checkout passes.

| Area | Evidence and Boundary |
| --- | --- |
| Linux GCC | Run the entire registered aggregate for this revision. Older local suite totals do not establish coverage of newly added suites or clean-checkout CI. |
| Clang/LLD | Historical local Linux x86-64 parity passed with GCC 13.3 and Clang/LLD 18.1.3, including 132 matrix executions and 32 diagnostic comparisons. See [parity scope](evidence/clang-parity.md). This changed publication tree and other targets/versions need their own evidence. |
| Sanitizers | The separate historical local GCC generated-program gate passed 132 ASan/UBSan executions over 33 fixtures and 40 matrix cases. See [sanitizer scope](evidence/m2-sanitizers.md); this is not this publication tree's acceptance or universal memory-safety proof. |
| Windows | Required in the baseline. Historical native Windows Server 2022 x64/MSVC acceptance applies only to its recorded revision, not this changed tree or Windows Clang/LLD. Capabilities remain conservative while current evidence and baseline toolchain scope are unresolved. See [scope](evidence/windows-scope.md). |
| Clean-checkout CI | Historical committed results do not verify this update. A real successful run must name this exact revision and include the complete positive-count registry. See [CI verification](evidence/clean-ci.md). |
| Agent evaluation | Local mocks and Bubblewrap-isolated fixture checks do not constitute provider results. Historical operator-held real-provider experiments are separate. Draft study configuration is unrun preparation, not an AI-advantage claim. No host-execution fallback is permitted. |
| Runtime measurements | Historical checked L001/C++ samples cover six families, 13 cases, and 104 raw samples. See [measurement scope](evidence/runtime-measurements.md). They do not measure this changed publication tree or establish a speed/memory advantage. |
| CMake | Historical local GCC debug, release, and sanitized compiler preset builds passed. A changed publication tree needs its own checks; these do not replace generated-program sanitizer or CI gates. |

Restrictions include no stable or floating array sort, no stored borrows or
partial moves out of `Array<T>` (owned `Array<T>` elements such as
`Array<Text>`, nested arrays, and owned records/enums are supported per
[decision 0060](decisions/0060-array-owned-elements.md)), no network package
resolution or package aliases, restricted trusted C FFI, conservative borrow
overlap, target-private layouts, and no Windows ABI claim. `Text` provides
explicit byte inspection and checked UTF-8 byte-boundary slicing
([decision 0059](decisions/0059-std-text-slicing.md)), with no implicit
`text[i]` or grapheme indexing. M6 contracts, attached tests, compile-time
execution, solver integration, richer containers, and direct LLVM remain
separate proposals. See [dependency notices](DEPENDENCIES.md) and
[setup](local-handoff.md). Local-package linking, library analysis, and
constant tools are scoped in the [technical update](technical-update.md);
native library generation remains unsupported.
