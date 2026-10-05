# 0029: Standard numeric operations

The public `std.num` integer suffixes are `i8`, `i16`, `i32`, `i64`, `u8`,
`u16`, `u32`, `u64`, and `usize`. For each suffix `s` naming type `T`:

- `std.num.parse_s(&Text) -> Result<T, NumericError>` parses ASCII decimal
  bytes with an optional leading `+` or `-`. A sign must be followed by at
  least one digit. Leading zeros are accepted. Whitespace, underscores,
  hex prefixes, non-ASCII digits, embedded NUL, and trailing data yield
  `NumericError.InvalidFormat`. A well-formed value outside `T`, including
  any negative spelling for an unsigned target, yields `OutOfRange`.
  InvalidFormat takes precedence when malformed data also has a long digit
  run. The parser checks before accumulating; it does not overflow C integer
  arithmetic.
- `std.num.to_s(value) -> Result<T, NumericError>` accepts a typed integer,
  F32, or F64. In-range values return `Ok(T)`. Values outside the target's
  range return `OutOfRange`; NaN and either infinity return `NonFinite`.
  Finite floats truncate toward zero after the range check. Negative
  fractions are out of range for unsigned targets. The call never silently
  widens, narrows, or changes an already typed argument.
- `std.num.format_s(value: T) -> Text` formats a typed integer in decimal.
  `format_f32(F32)` and `format_f64(F64)` also return Text, using 9 and 17
  significant decimal digits respectively on the current C17 runtime.
  Float special-value spelling is target-runtime-specific; cross-toolchain
  textual parity remains unverified. Formatting may trap on allocation
  failure, as other Text-producing operations do.

`NumericError` is a compiler-supported Copy enum with qualified variants
`NumericError.InvalidFormat`, `NumericError.OutOfRange`, and
`NumericError.NonFinite`. It can be matched exhaustively or propagated in a
`Result` with an exact matching error type. The older
`std.num.to_s_or_trap(value)` names remain available as explicit trapping
compatibility operations.

`std.num.wrapping_add(a, b)`, `wrapping_sub(a, b)`, and `wrapping_mul(a, b)`
retain their named, same-integer-type modulo-2^width semantics. They are not
implicit overflow modes or conversion operators. No implicit numeric
conversion is introduced. `tests/std_num.sh` counts GCC debug/release
boundary and error results; Clang/LLD and other target parity are separate
gates.
