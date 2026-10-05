# Decision 0050: Windows belongs in the baseline

On 2026-09-27, the project owner explicitly decided that L001 should run on
Windows. Windows is therefore an approved baseline target, not a deferred
platform. This decision does not itself establish support or change the
current `unsupported` capability status.

The local MSVC 19.38 probe builds the compiler and passes 23 counted
generated-program, trap, and rejection cases in debug/release configurations.
The complete GCC fallback suite also passes, but it is Linux evidence. Before
Windows can be marked supported, a committed-revision Windows CI probe and an
independently passing Windows program/tool matrix must be recorded. Known gaps
include UTF-8 filesystem path behavior, native FFI and aggregate layout
parity. See `docs/evidence/windows-scope.md` for observed
results and outstanding evidence.
