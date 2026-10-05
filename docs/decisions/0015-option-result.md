# 0015: Copy Option and Result instantiations

This records the original Copy-only slice. Owned payloads, consuming match,
and Result propagation are now implemented by [decision 0021](0021-question-mark.md).

The compiler creates nominal tagged layouts for concrete `Option<T>` and
`Result<T,E>` types. `Some`/`None` resolve only against an expected `Option`
type; `Ok`/`Err` resolve only against an expected `Result` type. An unannotated
constructor is ambiguous and requests a type annotation. Variant matches use
unqualified patterns and remain exhaustive, as for user enums.

Only instantiations whose payloads are accepted Copy types reach MIR and C
emission. Nested Copy sums, records, and user enums are supported. Synthetic
HIR layouts reserve `requires_cleanup` for future owned payload handling;
the checker clears it only for accepted Copy instantiations, and the MIR
verifier rejects layouts still requiring cleanup. `Text`, arrays, and other
owned payloads remain gated before emission. This is not the owned `Option`
or `Result` implementation, nor a replacement for later deterministic drops.
