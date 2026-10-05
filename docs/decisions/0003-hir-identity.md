# 0003: HIR identity and source origins

Status: accepted for the M0-to-baseline transition.

The CST owns concrete tokens and trivia. `SemanticModel` builds a separate HIR
from an error-free CST. HIR nodes preserve structured syntax and source-origin
links but do not own token spelling or trivia. The M0 checker resolves function
and parameter uses through this service and writes checked expression `TypeId`s,
resolved `SymbolId`s, and Copy modes back to the HIR. `check --dump-hir` prints
that same checked model. Later resolver, analysis, and query tools must extend
this service rather than create independent name/type tables.

IDs use fixed, domain-separated FNV-1a hashes, not `std::hash`:

- `FileId` hashes a lexically normalized path. Moving or renaming a file changes
  its `FileId`.
- `ModuleId` hashes the declared qualified module name.
- Declaration `SymbolId` hashes module name, declaration kind, and declared
  name. Formatting, body edits, and signature edits keep this ID; separate
  interface/body hashes will represent signature/body changes later. Renaming
  a declaration or moving it to another module changes its ID. Moving a file
  without changing its declared module does not change declaration IDs.
- Parameter `SymbolId` hashes its owner ID, position, and name. Reordering or
  renaming a parameter may change its ID.
- `TypeId` hashes the canonical structural type spelling, including borrow mode
  and generic arguments. Later nominal type resolution uses declaration IDs.
- `NodeId` is a snapshot-local one-based index. It is not persistent across
  edits. Every origin carries `FileId`, byte span, CST node index, and a hash of
  the exact source document. External tools must carry a document version/hash
  with `NodeId` and reject stale edits.

There is no automatic rename or move mapping yet because no edit transaction
service exists. A future refactor service can report old/new IDs when it owns
both snapshots; arbitrary external edits have no promised mapping.

Specification slots are present and empty. Verification status is
`not_requested`, never `proven`. Declared effects are recorded syntactically;
inferred effects and non-M0 types/ownership remain unknown until later semantic
milestones. Syntax acceptance alone does not permit C emission.
