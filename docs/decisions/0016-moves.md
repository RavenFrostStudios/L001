# 0016: Explicit moves and definite availability

This is the historical move-analysis slice. Owned enum payloads were added
later in [decision 0021](0021-question-mark.md).

`Text` is classified as owned/non-Copy. Records derive Copy only when every
field is Copy; records containing Text are owned. User enums and builtin sums
also classify transitively, but their owned payload construction/matching is
still gated pending cleanup and consuming-match lowering.

At this milestone, the only executable owned source is an immutable Text
literal backed by immortal generated-C bytes. Whole owned locals and
parameters require `move name` when transferred to a binding, call, record
constructor, or return. Fresh literals, constructors, and function results
transfer directly. Moving a record field is forbidden; Copy fields may be read
without consuming the record. A moved mutable local can be reinitialized.
Replacing a still-live owned local or discarding an owned expression is gated
until deterministic cleanup is implemented.

Availability is a definite property: branch joins intersect available paths,
and loop headers incorporate fallthrough and continue backedges. Break exits
participate in the post-loop join. Copy values remain reusable, including
after explicit `move`. The MIR carries an explicit Move operation, but does
not yet claim destructor/drop invariants. No Text allocation, clone, equality,
concatenation, borrow, or general owned payload runtime is implemented here.
