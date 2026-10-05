# 0018: MIR ownership and cleanup

This describes the original cleanup slice. Enum payload destruction and
Result propagation were added in [decision 0021](0021-question-mark.md).

Each owned parameter or local has a MIR owner slot. `Own`, `Move`, `Drop`, and
`DropValue` make initialization, transfer, scope cleanup, and discarded fresh
values explicit. A per-slot generated-C live flag handles branch and loop
joins; `Drop` tests and clears it. The MIR verifier checks owner types,
double initialization, moves from unavailable slots, double drops, and live
slots at returns with a CFG fixed point. Malformed missing/double-drop MIR
fixtures are counted in the MIR suite.

Owned locals drop in reverse initialization order at normal block exit.
Returns clean all active scopes and owned parameters; break and continue clean
the scopes exited by the edge. Owned replacement evaluates its RHS first,
drops the old live value, then owns the replacement. This also applies to
owned record fields and mutable borrowed referents. A move during a field
assignment's RHS cannot invalidate the parent place. Shared borrows of owned
temporaries keep the referent through the call and drop it afterward. A trap
is not promised cleanup by the language design.

At milestone 0018, the executable owned values were immortal-literal-backed
`Text` and records containing it. `L001_TEST_DROP_TRACE` adds test-only drop
events so debug/release fixtures can assert exact order and once-only
behavior. Text refcounting now uses these cleanup edges (see
[decision 0019](0019-text-runtime.md)); Array storage and owned enum payloads
remain unimplemented. Local GCC tests do not establish Clang/LLD parity or
full-baseline ownership safety.
