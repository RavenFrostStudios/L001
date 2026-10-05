# Decision 0038: Versioned checked symbol metadata

The compiler exposes schema-v1 function and named record/enum summaries from
the same CST, HIR, effect checker, and MIR-verification path as `check`.
`check --dump-metadata` emits one JSON document. A manifest project reports
original qualified names, file paths, and byte spans, not linked C names or
synthetic linked-source offsets. The later `inspect` command can consume this
service without building a second resolver.

Each summary has the stable `SymbolId`, `FileId`, source span, parameter and
return types with ownership modes, declared and inferred effects, resolved
callees, referenced types, and empty future specification slots. `source_hash`
fingerprints the declaration's exact source bytes; `document_hash` is the
HIR's whole-file snapshot fingerprint. `interface_hash` covers the module,
declaration kind, visibility, and header tokens (all tokens for a named
record/enum). Function `body_hash` covers body tokens; extern and type
summaries use `null`. Hash domains are versioned and hashes are lowercase
64-bit hex fingerprints, suitable for local change detection, not a
cryptographic authenticity claim. Module public interface hashes are the
existing ModuleLoader hashes. Whitespace-only edits change document/source
hashes but preserve token-based interface/body hashes. Body edits keep the
promised symbol and interface identity; public signature or type-shape edits
change the affected interface hash.

Status fields are deliberately independent. A successful `check` sets only
`check: passed`; `test: not_run` and `proof: not_requested` do not change when
the project is built or an executable is run. Local allocation, mutation,
and trap flags come from the effect/HIR pass. Transitive cost and trap fields
remain `unknown`; they are not complexity or safety proofs. The local suite
checks body, formatting, function-signature, and type-shape changes; original
multi-module spans and callees; effect/cost population; schema validation;
and status non-promotion after a GCC build/run. Full M4 inspect/edit and proof
infrastructure remain separate work.
