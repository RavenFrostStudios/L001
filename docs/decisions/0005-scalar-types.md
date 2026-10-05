# 0005: Scalar types and initial local inference

Status: accepted for the M0-to-baseline transition.

Function parameter and result types remain explicit. The checked scalar set is
`Unit`, `Bool`, `I8`, `I16`, `I32`, `I64`, `U8`, `U16`, `U32`, `U64`, and `USize`.
`USize` is 64-bit on the current Linux x86-64 baseline; emitted C asserts that
target width. `Unit` has one source value, `()`, and permits `return;` from a
Unit function. Its private C representation is a zero-valued byte. `Bool`
uses C `_Bool` and only `true` or `false` source literals.

Unsuffixed integer literals use a known expected type from a return, parameter,
or annotated local binding. A literal without such context defaults to `I64`.
All integer literal magnitudes are range-checked for the resolved type, including
signed minimum spelling as unary minus plus one larger magnitude. A typed value
is never implicitly widened or narrowed, including at returns, calls, or local
initializers. Function names are unique within the current module; argument
types do not create overloads. The checker reports the offending expression's
byte span for range and mismatch errors.

Initialized `let`/`var` bindings may infer from integer, Bool, Unit,
parameter, or local-function-call initializers. An explicit local annotation
supplies expected literal type. Empty arrays and generic variants without a
type annotation are diagnosed as ambiguous, but their full semantics remain
deferred. Mutable assignment and nested lexical scopes are implemented in
A09 (see decision 0008); conditional/loop control flow remains later. Checked arithmetic
for all integer widths is now implemented in A07 (see decision 0006); F32/F64
semantics are implemented in A08 (see decision 0007). Syntax acceptance does
not turn other later operations into executable code.
