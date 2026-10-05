# Decision 0041: Preview-first declaration replacement

`l001c edit REQUEST.json [PROJECT] --json` accepts edit-request-v1 and always
returns one edit-response-v1 JSON object, including with `--diagnostics json`.
`apply` defaults to false. The expected hash is the 16-digit `document_hash`
reported by checked symbol metadata, not the declaration/source/interface hash.
The symbol must resolve by qualified name in that exact document. The
replacement must parse as one complete declaration of the same kind/name;
the checked `SymbolId` must survive the staged recheck. This supports function,
extern-function, record, and enum declarations currently represented in symbol
metadata. Top-level constants are not yet edit targets.

For manifest projects, the document must be inside the project root and in
the entry module's reachable graph. The edited source is supplied as an
in-memory override to the ordinary module loader. The linked program then
uses the same parser, semantic/effect pass, unsupported-syntax gate, checker,
MIR lowering, and MIR verifier as `check`; the entire reachable graph is
rechecked, including callers of changed public functions. No generated C or
user code is executed. Preview returns original declaration byte offsets and
old/new snippets bounded to 4096 bytes each, with a truncation flag. It never
writes. Apply additionally compares every checked module's current bytes,
checks the target inode and bytes again, writes and syncs a same-directory
temporary file, and atomically renames it over the target. An advisory lock
serializes cooperating edits. Stale, malformed, invalid, and observed
concurrent changes do not replace the target; temporary files are removed.

The Linux filesystem has no general atomic compare-and-swap rename for an
existing file. An uncooperative writer can still race between the final
comparison and rename, so this is an optimistic compare-before-replace
transaction rather than a guarantee against arbitrary external writers.
The local suite exercises stale hashes, duplicate/invalid requests, invalid
syntax and types, dependent signature failure, exact-span apply, preview,
bounded JSON, and deterministic target/dependent races at the comparison
point. Wider M4 acceptance and external concurrency stress remain separate.
