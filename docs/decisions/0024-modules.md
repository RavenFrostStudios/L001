# 0024: Qualified modules and public interfaces

Module loading applies to source files under a `src/` tree. Every file begins
with `module a.b;` and maps to `src/a/b.l001`. The root `src/main.l001` is the
sole path exception: it may declare the entry module using any qualified name.
`import a.b;` adds a direct dependency; uses remain fully qualified. The
standard module names `std.array`, `std.text`, `std.num`, `std.console`,
`std.fs`, and `std.process` may be imported without source files. Importing an
unimplemented API does not make its call legal. Other missing modules fail.
Wildcard imports, aliases, re-exports, and import cycles are unsupported.

Discovery scans candidate paths in sorted order, rejects case-folded path or
import-name collisions, validates declarations against paths, and traverses
imports deterministically. Declarations and visibility are collected before
body checking. Private names are usable within their own module; only `pub`
functions, records, enums, and constants are accessible through an import.
Public signatures cannot expose a private local type. All linked definitions
are checked and lowered together, so legal forward references work without
module initialization side effects.

`l001c check src/main.l001 --dump-interfaces` reports a deterministic
`l001-interface-v1` FNV-1a hash for each discovered module. A hash includes the
module name and sorted public declaration signatures and shapes; function
bodies, comments, whitespace, and private declarations do not affect it.
Changing a public signature changes its hash. Public constant values are
included because they affect consumers. Declared effect tokens are part of
public function signatures and their transitive requirements are checked.
Hashes are versioned compiler metadata, not a stable
public binary ABI or a formal semantic equivalence proof.

The current executable pipeline lowers linked module declarations through one
internal synthetic source snapshot. Diagnostics from parsed/checked linked
tokens map back to original files; runtime trap line numbers still refer to
that linked snapshot and need source-map integration before a richer diagnostic
gate. This implementation does not claim cross-module C ABI stability, Windows
support, or Clang/LLD parity. `tests/modules.sh` exercises GCC debug/release
multi-file execution, forward references, visibility, cycles, missing/path-
mismatched modules, case-fold collisions, body-stable interface hashes, and
discovery-order invariance.
