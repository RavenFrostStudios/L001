# Decision 0049: Local handoff is not baseline acceptance

The counted Linux GCC fallback is the current executable evidence. M5 adds
reproducible setup, static preset/workflow/link checks, dependency notices,
and honest capability statuses without upgrading external confidence. The
compiler's implemented capability names remain unchanged and are checked
against the feature map. `full_baseline` remains `not_implemented`.
The existing `0.1.0-m1` build/cache identifier is left unchanged to avoid
unrelated metadata/cache churn; capability fields describe the later slices.

CMake presets use version 2 (CMake 3.20) and Ninja for debug/release builds;
the ASan+UBSan preset is GCC/Clang-only. The manual-dispatch CI workflow makes
clean checkout and optional Clang/LLD, sanitizer, and Windows probes available
for later environments. Its presence is not evidence that those jobs ran.
Clang/LLD M0 and compiler-sanitized probes are narrower than full parity and
the M2 generated-program sanitizer gate. Local CMake execution is not claimed
because CMake/Ninja are absent here. Benchmark harness smokes are not model
or runtime measurements. A project license remains an owner decision.
