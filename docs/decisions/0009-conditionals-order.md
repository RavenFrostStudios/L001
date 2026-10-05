# 0009: Conditionals, Bool flow, and evaluation order

Status: accepted for A10 on the local GCC fallback path.

Conditions and both operands of `&&`/`||` must be Bool. `!` negates Bool.
`&&` and `||` lower to MIR branches: their right operand executes only when
needed. If statements support optional `else` and `else if`; an if expression
requires an `else` expression of the same type. Only the selected branch
executes. Definite-return checking requires both if-statement branches to
return or diverge before treating following statements as unreachable.

MIR uses explicit branch edges and block parameters for live local values and
if-expression results. Mutable values updated in a branch rejoin through those
parameters. Calls materialize every argument as a separate MIR value in
source order, then pass only values to the generated C call. This avoids C's
unspecified argument evaluation order. Record construction remains gated; its
future field lowering must use the same left-to-right single-evaluation rule.

`panic("message")` is a diverging intrinsic statement. Its single argument
must be a quoted Text literal; general Text values and Text APIs remain
deferred. Panic terminates with status 101 and reports the original source
line and UTF-8 message bytes. It satisfies the explicit-return requirement
for its path. Panic as a value-producing branch is not yet supported.
