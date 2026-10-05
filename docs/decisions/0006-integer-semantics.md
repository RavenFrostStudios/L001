# 0006: Checked integer operations

Status: accepted for A07 on the Linux x86-64 GCC fallback path.

All fixed integer widths and 64-bit `USize` use checked addition, subtraction,
multiplication, negation, division, and remainder. Overflow, unsigned
underflow, division by zero, and signed minimum divided or remaindered by
`-1` trap with the source line in debug and release. Signed quotient truncates
toward zero and remainder has the dividend's sign. Signed minimum spellings are
typed literals. Generated C uses compiler overflow builtins before arithmetic,
and the GCC regression suite also executes generated C under UB/shift sanitizers.
Negation of a typed unsigned value is checked: zero remains zero, and nonzero
traps. A negative unsigned literal remains a type error.

Only unsigned integers support `&`, `^`, `|`, `~`, `<<`, and `>>`. A shift count
must be the same type as its left operand and must be less than that type's
width. Left shift follows unsigned bitwise modulo arithmetic. Signed bitwise
and shift operations are rejected during checking.

`std.num.wrapping_add(a, b)`, `wrapping_sub`, and `wrapping_mul` require two
operands of the same integer type and return that type modulo 2^width. Signed
results use bit-preserving unsigned arithmetic, not overflowing signed C.

`std.num.to_i8_or_trap(value)` and corresponding names for `i16`, `i32`,
`i64`, `u8`, `u16`, `u32`, `u64`, and `usize` explicitly range-check a typed
integer and trap on failure. These compatibility intrinsics coexist with the
Result-returning conversions and Text parsing added in
[decision 0029](0029-std-num.md). Float-to-integer trapping conversion was
added in A08. No implicit conversion is added.
