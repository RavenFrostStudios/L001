# 0017: Restricted call borrows

Function parameters may be `&T` or `&mut T`. Calls can pass an explicit borrow
or forward a borrowed parameter; a mutable parameter can be reborrowed for a
nested call. Shared borrows can refer to temporaries through the complete call.
Mutable borrows require an initialized mutable root or field place. Borrowed
record fields read and mutate the referent without moving its parent record.
There is no general pointer expression.

The move/borrow pass evaluates call arguments in source order while keeping
earlier borrow roots active through the entire call, including nested argument
evaluation. Borrowing sibling fields from the same root conflicts whenever
either borrow is mutable. A later move or mutable call on an earlier borrowed
root is rejected. Temporary borrows end at the call boundary. Borrows cannot
be stored in locals, record/enum/generic payloads, or constants, and cannot be
returned. The MIR verifier checks borrow referents, field references, stores,
and call signatures before C emission.

At this milestone, owned replacement through a mutable borrow was gated;
[decision 0018](0018-cleanup.md) adds cleanup for the currently executable
owned values. Arrays and reallocating Text/Array operations remain deferred;
any future operation that can reallocate must participate in the same
root-overlap analysis. The local suite covers GCC debug/release, not Clang/LLD
parity or a complete M2 ownership runtime.
