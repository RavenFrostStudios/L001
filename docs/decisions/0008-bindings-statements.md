# 0008: Bindings and straight-line statements

Status: accepted for A09 on the local GCC fallback path.

`let` and `var` require initializers; both may infer their type from the
initializer or use an explicit annotation. Only `var` permits assignment.
Assignments are statements, require a visible simple local name as target,
and preserve the binding's type. Parameters and `let` bindings are immutable.

Every function body and standalone nested block is a lexical scope. A binding
may not shadow a visible local or parameter, while disjoint completed blocks
may reuse a name. A name is available only after its initializer and only
until its block ends. The checker diagnoses unknown or out-of-scope uses,
missing initializers, type mismatches, and writes to immutable names.

Every function requires an explicit reachable return, including Unit
functions (`return;`). A statement after an unconditional return, including
a return inside a standalone nested block, is rejected as unreachable.
Expression statements evaluate their expression and discard its result.

HIR retains binding and use symbols with source origins. MIR lowers mutable
assignment to a new value definition for the same local symbol; reads use the
current definition. Conditional statements were added in A10 (decision 0009),
with branch-sensitive return analysis. Loops and nonlocal control flow remain
gated for later milestones.
