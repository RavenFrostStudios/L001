# Current Limitations and Evidence

This is a local implementation snapshot, not an M0-M5 baseline-complete claim.
The [capability report](../schemas/capabilities-v1.json) is the machine-readable
implemented/unsupported list; [reference.md](reference.md) gives semantics for
the supported subset. A production that parses can still be rejected before C
emission. Contract keywords and `test`/`verify`/`eval` commands reject; there
is no solver, formal proof, or general compile-time evaluator.
The `0.1.0-m1` compiler version string is retained as the current build/cache
identifier; the version text is not a milestone-completion statement. Consult
the implemented and verification fields of the capability report instead. The
built-in capability snapshot remains deliberately conservative (`windows_target`
still listed unsupported); external fields now say `consult_snapshot_evidence`,
not that all historical work was unrun. [Current reconciliation](evidence/reconciliation.md)
binds fresh attempts to exact sources and preserves older records. Its default
verifier must not accept unresolved owner-required Windows/clean-checkout evidence
as whole-baseline completion. Local-package source linking is now implemented for manifest
commands ([decision 0054](decisions/0054-local-packages.md)); Windows MSVC vs.
Clang/LLD baseline toolchain wording remains open. See the historical
[release-readiness audit](release-readiness-2026-10-05.md).
Legacy milestone, `pending`, `not_verified`, and `local_gcc_only` capability
labels describe the original local verification slices, not live external gate
outcomes; consult the snapshot evidence for those outcomes.

The rows below retain the historical records' dates and boundaries. Fresh local
refreshes and their source hashes are reported separately in the current
reconciliation linked above; no old record is rewritten as a new result.

| Area | Evidence scope and boundary |
| --- | --- |
| Linux x86-64 GCC fallback | `bash tests/all.sh` runs the entire explicit registry, including new evidence-verifier self-tests. See [current reconciliation](evidence/reconciliation.md) and its hashed full aggregate receipt for fresh outcomes, rather than inferring a pass from the older focused or split runs. The previous separate 900-second attempt remains incomplete/unpassed (`exit 143`); a later unrestricted full pass does not retroactively satisfy that timeout. Local GCC results are development evidence, not cross-target parity. |
| Clang/LLD | Refreshed local Linux x86-64 parity on 2026-10-05 passed 58 suites and 3,169 cases per backend with GCC 13.3/Clang/LLD 18.1.3, 132 execution comparisons and 32 diagnostic comparisons ([record](evidence/records/l001-clang-lld.json)). At that audit checkpoint the production compiler/schema/CMake inputs matched committed Windows/GCC CI revision `a6001209ec9709f12e6cfb4b96e67a7c1b502859`. The later package changes invalidate that current-candidate correspondence; this is historical scoped evidence, not clean-checkout Clang CI, Windows Clang/LLD parity, or a latest-worktree rerun. See [parity evidence](evidence/clang-parity.md). |
| Sanitizers | The local GCC generated-program M2 gate passed 132 ASan/UBSan debug/optimized executions over 33 fixtures, alongside 40 Section 24 matrix cases ([evidence record](evidence/m2-sanitizers.md), [JSON record](evidence/records/l001-m2-sanitizers.json)). Its 2026-09-27 snapshot differs from the later audit candidate in 27 recorded input paths, including behavioral changes to checked arithmetic, constant folding and the driver. It is historical evidence, not refreshed current-candidate sanitizer confidence ([release-readiness audit](release-readiness-2026-10-05.md)). Sanitized compiler CI and other target/toolchain parity remain unrun. |
| Windows | Owner-required support is verified for native Windows Server 2022 x64/MSVC 19.44.35229 C17 at committed revision `a6001209ec9709f12e6cfb4b96e67a7c1b502859` (Actions run `37318161580`): real private CI passed 66 debug/release cases across all eight required families, with independently checked artifacts ([record](evidence/records/l001-windows-scope.json)). It is not an every-Windows, ARM64, MinGW, Windows Clang/LLD, or latest-tree guarantee; whether MSVC satisfies or adjusts the design's Section 15 Windows Clang/LLD wording remains an open scope question, and the built-in capability snapshot stays conservative pending reconciliation. See [Windows scope](evidence/windows-scope.md), [decision 0050](decisions/0050-windows-baseline.md), and [decision 0053](decisions/0053-windows-native-matrix.md). |
| Clean checkout CI | Private real CI passed all 58 required Linux GCC suites and 3,172 cases for committed revision `a6001209ec9709f12e6cfb4b96e67a7c1b502859` ([clean-checkout evidence](evidence/clean-ci.md), [record](evidence/records/l001-clean-ci.json)). This covers that recorded Linux GCC snapshot, not later uncommitted worktree suites or non-GCC CI jobs. |
| Agent evaluation | Offline runner/isolation cases pass. The bounded [owner-approved xAI rerun](../benchmarks/agent/xai-comparison-rerun-results-2026-10-12.md) ([gate evidence](evidence/agent-evaluation.md), [record](evidence/records/l001-agent-evaluation.json)) completed all 84 first-attempt submissions across seven families (L001 28/28, Python 28/28, C++ 27/28 acceptance passes; 974 cases); the [earlier incomplete run](../benchmarks/agent/xai-comparison-results-2026-10-12.md) is preserved unchanged, and [manual web-interface evaluations](manual-evaluation-2026-10-05.md) remain supplementary feasibility notes. Separately, [pilot-protocol.md](../benchmarks/agent/pilot-protocol.md) records local qualification of 24 draft multi-file benchmark fixtures with 69,144 reference-case executions and 720 seeded-defect profile checks (`provider_calls: 0`); this is local fixture qualification, not 24 model solutions or the planned 360-trial provider study (which still awaits independent review, repair/evidence workflow qualification, and spending/sharing approval). The CLI handshake and single-task connectivity run (`p01-saturating-add`) is an unscored connectivity pilot, not formal comparison evidence. Two repeats, unequal reference lengths, prior training exposure, and text-only context reuse do not establish general AI-authoring superiority. The three-language runner uses bounded Bubblewrap isolation; the original adapter harness has workspace separation only. |
| Runtime and memory | The [local native gate](evidence/runtime-measurements.md) ([record](evidence/records/l001-runtime-measurements.json)) passed 13 equivalent cases and 104 raw L001/C++ samples with per-process RSS, checksums, versions, flags, and pinned CPU affinity on the historical 2026-09-27 compiler snapshot. Its 27 differing input paths are documented in the [release-readiness audit](release-readiness-2026-10-05.md). That historical record alone does not validate the current candidate; fresh attempts are indexed in the current reconciliation. No speed or memory-advantage claim is established, and broader host/toolchain comparisons remain unrun. |
| CMake presets | Debug, release, and sanitized compiler configure/builds passed with GCC in a temporary CMake/Ninja environment on the historical 2026-09-27 snapshot ([gate record](evidence/records/l001-cmake-gcc.json)). The later audit found 27 differing compiler/manifest input paths and changed Windows CMake settings ([release-readiness audit](release-readiness-2026-10-05.md)); this historical preset record is not current-candidate evidence and remains separate from the M2 generated-program sanitizer and clean-checkout CI gates. |

Other deliberate restrictions include no float or stable array sort; no stored
borrows or partial moves out of `Array<T>` (owned `Array<T>` elements such as
`Array<Text>`, nested arrays, and owned records/enums are supported per
[decision 0060](decisions/0060-array-owned-elements.md)); no network packages,
aliases or re-exports; restricted, trusted C FFI; conservative borrow overlap;
target-private C record/enum/array layouts; and no stable public or Windows ABI
claim. See [dependency notices](DEPENDENCIES.md)
and [handoff commands](local-handoff.md). M6 contracts, attached tests,
compile-time evaluation, solver integration, richer containers, and direct LLVM
are separate proposals, not placeholders that count as implemented behavior.

Local packages use a single collision-checked qualified module namespace with
per-package direct dependency visibility, not versioned or aliased package
names. Use a project/manifest path for package-aware check/build/emit/inspect;
source-file commands keep source-tree-only behavior. Explicit `--library` checks,
inspection, edits and HIR/MIR emission allow a missing `main`, but only analyze
the reachable import graph; unimported files are not implicitly type-checked.
Native static/shared library generation remains unsupported. `Text` provides
explicit byte inspection (`byte_at`, `find_byte`, `to_bytes`) and checked UTF-8
byte-boundary slicing (`slice_utf8`, [decision 0059](decisions/0059-std-text-slicing.md)),
with no implicit `text[i]` or grapheme indexing. Scalar constants are now exposed through
opt-in v2 metadata/inspection and existing checked edits; default v1 metadata
still covers only functions/types. Constant tooling does not enable owned
constants, function calls in constant evaluation or general compile-time code.
V2 interface hashes are a separate tooling view, not a new cache domain or ABI.

The 2026-10-16 package implementation changes compiler inputs. Existing scoped
Clang/Windows and older sanitizer/CMake/runtime passes above remain intact as
historical evidence, not validation of this changed candidate. Only independently
validated fresh records selected by the current reconciliation can support new
current-candidate parity or safety claims; remaining external blockers stay explicit.
