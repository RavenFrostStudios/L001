# Decision 0039: Checked inspection and intermediate emission

`l001c inspect symbol|callers|layout NAME [PATH] --json` runs the normal
resolver, checker, and MIR verifier before returning inspection-v1 JSON.
`--json` is accepted explicitly and JSON is the default. Unknown names return
status 1 with `L001-QUERY-001` in the same versioned envelope. Qualified
names must match exactly; an unqualified guess is not silently resolved.

Symbol summaries reuse schema-v1 metadata. The default excludes source body
text. `--body` includes the original checked function block, capped by
`--max-body-bytes` (default 16 KiB). `--depth` (0-3) expands resolved callees
and `--max-items` (1-16, default 8) caps expanded summaries, caller sites,
and layout members. Signatures are capped at 2 KiB. Every clip reports a
reason and an omitted lower bound in `truncation`; a deliberate depth value
is not itself considered truncation. Optional body and expansion do not turn
unknown transitive costs into known claims.

Caller results scan HIR `Call` nodes with resolved `SymbolId`s, then map linked
module spans to original source files. Comments, strings, and similarly
spelled but inaccessible names cannot become caller references. Layout
results use verified MIR aggregate layouts and the same built-in dimension
helper used by MIR. They carry `c17-pointer64-align8-v1` and
`public_abi: false`; no other target or Clang/LLD parity is claimed.

`emit --kind hir|mir|c` uses the same checked pipeline. HIR and MIR text have
version headers, and MIR lists blocks, typed operations, origins, and
terminators. `--diagnostics json` keeps these strings or an inspection object
inside the diagnostics envelope without mixing progress into stdout. The
local suite validates the inspection schema, exact caller spans, decoy text,
record/enum/array/scalar/Text layouts, bounded output, unknown names, and
all three emission kinds. Transactional editing and later M4 work remain
separate.
