# 0021: Consuming matches and Result propagation

Owned enum, `Option<T>`, and `Result<T,E>` layouts use tag-dispatched
destructors that visit only the active payload. `match move value` consumes an
owned local or parameter. A selected payload binding receives ownership;
an `_` payload is dropped, and a wildcard arm drops the entire selected
value. Copy enums retain nonconsuming match behavior. Borrowed owned enums
cannot be consumed, and partial moves from record fields are not supported.

Postfix `?` consumes a `Result<T,E>` value. The enclosing function must
return `Result<U,E>` with exactly the same `E`. The `Ok` payload becomes the
expression value; on `Err`, the payload is transferred into the return
Result after live locals and earlier in-flight owned expression values are
cleaned up. There is no implicit error
conversion. A bare expression statement of Result type is an error.

`std.discard_result(value, "reason")` is the deliberate escape hatch. The
reason must be a nonempty quoted Text literal; project code should also
include a call-site comment explaining why ignoring the error is safe. An
owned local passed to the operation still requires explicit `move`.
The operation drops the active owned payload, if any, exactly once.

The GCC debug/release suite checks transfer, wildcard and ignored-payload
destruction, early-error cleanup (including a prior heap-backed call
argument), Copy and owned Results, type diagnostics, and ASan/UBSan for
representative paths. It does not establish Clang/LLD parity
or completion of the rest of M2.
