# 0004: Verified MIR before C emission

Status: accepted for the M0-to-baseline transition.

M0 checked HIR lowers to typed MIR before `check`, `emit`, or `build` succeeds.
The C backend consumes MIR only. A function has numbered basic blocks,
block parameters for incoming values, ordered operations, and exactly one
terminator per block. M0 currently lowers one entry block and a return;
`Jump` and `Branch` with typed edge arguments establish the CFG contract for
later control-flow lowering. Direct cross-block value reads are forbidden:
values must be forwarded through block parameters.

Arithmetic lowering evaluates operands left to right, inserts a distinct
`Check` operation, then the matching typed `Unary` or `Binary` operation.
The backend emits the check through the existing trap helpers before the
arithmetic. Call arguments are computed into MIR values in source order before
the C call, so C's unspecified argument evaluation order cannot reorder them.
Minimum signed literals become a typed constant after checker validation.

Every operation and terminator retains a source origin. Synthesized arithmetic
checks carry the source expression's `NodeId` and the `m0-mir-lowering` pass
name. The verifier rejects missing terminators, missing entry/successor blocks,
edge arity/type mismatch, wrong return or branch types, duplicate values,
unavailable loads, invalid call signatures, mismatched or absent arithmetic
checks, and invalid origins. The backend invokes the verifier again at its own
entry, so callers cannot bypass it by skipping driver verification.

This gate does not claim complete baseline MIR semantics. Ownership moves,
drops, bounds checks, non-M0 types, and structured control-flow lowering are
later milestones. Syntax accepted by the CST remains blocked before C emission
until those semantics exist.
