# 0011: Scalar match and restricted constants

Status: accepted for A12 on the local GCC fallback path.

Scalar `match` is a statement. A Bool match must cover `true` and `false`, or
end with `_`. An integer match requires `_`; integer patterns are typed to
the subject and may be negative for signed types. Duplicate normalized
literal patterns, arms following `_`, and arms following complete Bool
coverage are errors. The subject is evaluated once. Arms lower to MIR
branches, and mutable outer locals rejoin through block parameters. Enum
patterns, guards, bindings, and `match move` remain gated.

Top-level `const NAME: Scalar = expression;` requires an explicit scalar
type. Folding permits scalar literals, unary/binary scalar operators, and
references to other top-level constants. It rejects function calls and
other expression forms. References can be forward; cycles are errors.
The checker uses the same type rules as runtime expressions, checks integer
range and traps, and rejects nonfinite floating results before C emission.
Bool operators short-circuit. This is ordinary restricted constant folding,
not a general compile-time evaluator.
