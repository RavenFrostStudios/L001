# 0014: Nominal Copy enums

This records the original Copy-only slice. Owned payload matching is now
implemented by [decision 0021](0021-question-mark.md).

This is an M2 slice, not completion of owned payloads or generic Option/Result.
Named enums have qualified variants (`Type.Variant`) and positional payloads.
Values are nominal: equal layouts with different enum names are distinct types.
The compiler rejects duplicate variants, wrong constructor or pattern payload
arity and types, nonexhaustive matches, and inline recursion across records
and enums. Variant patterns bind Copy payloads in their arm only; `_` discards
a payload, and a wildcard arm may cover remaining variants. Nested patterns
and guards remain unsupported.

Currently accepted enum payloads are scalar or Copy record/enum values, so
the enum itself is Copy. `match move` on these values has the same observable
behavior as a Copy match; owned payload transfer is deferred. The C backend
uses an inline tag plus union of per-variant structs, zero-initializes each
constructor, and checks the tag before every payload read. The MIR verifier
checks layout dependencies and operation types before emission. No heap
boxing or public C ABI layout guarantee is claimed.
