# Decision 0044: Reference Scope and Conservative Claims

The current [reference](../reference.md) describes the executable 0.1 subset,
not every production in the approved design. The [grammar](../grammar.ebnf)
remains the concrete-syntax contract; parser acceptance alone never licenses
HIR checking or C emission. Historical milestone decisions record what was
available at their time. Where an older decision says an operation was gated,
the current reference and later decisions describe its present status.

Conservative boundaries retained in the reference:

- Module dependencies are resolved and hashed, but only the entry project's
  `src/` tree supplies source modules. No cross-package source import claim.
- Effects cover declared external `io`/`ffi`; allocation, mutation, and traps
  are separate local facts, not a purity, resource, or termination proof.
- Owned arrays require Copy elements; borrow overlap uses the whole root;
  field-disjoint mutable borrows and escaping borrows are not accepted.
- Numeric arithmetic checks by default. Result-returning named conversions
  coexist with older trapping names; neither introduces implicit coercion.
- Text is byte-length aware, not a Unicode character-indexed container.
  Filesystem writes are not atomic. Native C definitions and ABI agreement
  remain trusted external input; generated aggregate layouts are private and
  target-specific.
- Cost reports list known local sites and documented algorithmic bounds, not
  measured allocations or universal complexity proofs. FNV content hashes
  are cache freshness keys, not adversarial integrity guarantees.
- A local GCC debug/release suite is evidence for that fallback path only.
  M2 sanitizer acceptance, Clang/LLD parity, other platforms, benchmarks,
  and full M5 evaluation remain separate gates.
- The check/test/proof metadata slots are independent. Compilation can set
  check to passed; local tests do not set proof to proven. No solver or
  implemented `test`/`verify`/`eval` command exists.

The [feature map](../feature-map.json) accounts for every capability in the
versioned report with one reference section, registered suite, and locally
checkable example per group. `tests/reference_docs.sh` checks coverage,
links, grammar production names, decision anchors, and positive examples. This
is documentation consistency evidence, not semantic equivalence proof.
