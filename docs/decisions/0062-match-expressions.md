# 0062: Match Expressions

Extends L001's exhaustive `match` statement with value-producing `match`
expressions (`match [move] subject { pattern => expr, ... }`).

## Semantics

- Supports Bool, fixed-width integer (with wildcard `_`), Copy enums, and owned
  enums (`Option<T>`, `Result<T, E>`, user enums) via `match move`.
- Every arm evaluates an expression of the same unified result type (inferred
  from context or the first arm); borrows cannot escape through a `match`
  expression.
- Owned payload bindings introduced by an arm are tracked by move analysis and
  MIR drop flags: moved payloads transfer cleanly to the match result while
  unmoved sibling payloads and `_`-ignored payloads are dropped deterministically
  before joining.
- Early `?` propagation inside a match expression arm cleans up both arm-local
  payloads and outer function locals before returning `Err`.
- Exhaustiveness, unreachable-arm, duplicate-arm, qualified-variant, and
  `match move` rules mirror `match` statements identically.
- Existing `match` statements (`pattern => { ... }`) remain unchanged.
