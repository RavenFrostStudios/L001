# 0010: Loops and range control flow

Status: accepted for A11 on the local GCC fallback path.

`while condition { ... }` evaluates a Bool condition before each iteration.
`for name in start .. end { ... }` is a half-open range: it visits values
from `start` up to but not including `end`, and runs zero times when
`start >= end`. Both endpoints are evaluated exactly once, in source order,
before the first comparison. They must have the same integer type; an
unconstrained pair of integer literals defaults to I64. The loop variable is
immutable and scoped to the body. It may not shadow a visible name.

`break` exits and `continue` advances the nearest enclosing loop. Neither is
valid outside a loop. In a `for`, continuation advances the iterator with a
checked addition before the next comparison. Since the body is entered only
when the iterator is less than the typed end, this addition cannot overflow,
even for an end at the type maximum. The range end and mutable outer locals
are carried through MIR block parameters, including nested branches and
backedges. Loop exit joins preserve changes to outer mutable locals.

Checker flow analysis distinguishes fallthrough, return/divergence, break,
and continue. Loop bodies may not execute, so a return inside a loop alone
does not satisfy a non-Unit function's explicit-return requirement. A
following return is required, including after a literal `while true`; proving
unconditional loop divergence is outside this slice. Statements after an
unconditional break or continue are unreachable. Labels and range steps
remain deferred.
