# L001 Benchmark Reference

L001 - Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.
This standalone reference covers the seven small L001 benchmark tasks only.
It contains no project history, private decision notes, or acceptance tests.
It describes the current Linux x86-64 benchmark target, not a stable ABI.
Reference revision: 2 (2026-10-12).

## Files and Declarations

Each UTF-8 file begins with `module path;`, then imports, then declarations.
`src/api/model.l001` declares `module api.model;`. Cross-module declarations
must be `pub`, explicitly imported, and used with qualified names. Imports
cannot form cycles. Standard modules can be explicitly imported as well.

Functions have explicit parameter and return types:

```l001
module arithmetic;
pub fn difference(a: I64, b: I64) -> I64 {
    return a - b;
}
```

Records are nominal value types. A constructor must supply every field once:
`record Pair { left: I64, right: I64 }` and
`Pair { left: 3, right: 4 }`. Access fields with `p.left`.
Records whose fields are Copy are Copy. Enums use qualified variants:
`enum Choice { Present(I64), Empty }`, `Choice.Present(3)`, `Choice.Empty`.
Public records and enums use `pub record` and `pub enum`.

## Values and Control Flow

`let` is immutable; `var` permits assignment. Both require an initializer.
Use `var count: USize = 0;` and `count = count + 1;`.
Assignment is a statement. There is no `+=`, `++`, cast, method-call syntax,
or shadowing of a visible local or parameter.

Scalars include Bool, Unit, I8/I16/I32/I64, U8/U16/U32/U64, and USize.
USize is unsigned 64-bit on this target. Bool values are `true` and `false`.
Typed numeric values never implicitly widen or narrow. Literals take their
expected type; otherwise integer literals default to I64. Negative minimum
literals, including `-9223372036854775808` in I64 context, are accepted.

Integer `+`, `-`, `*`, `/`, `%` are checked, including unsigned subtraction.
Overflow, zero division, and signed minimum divided or remaindered by -1
trap in debug and release. Division truncates toward zero; remainder has the
dividend's sign. Comparisons require the same operand type and produce Bool.
Parenthesize comparisons when helpful; chained comparisons are rejected.
`&&` and `||` short-circuit. Arguments and operands evaluate left to right.

```l001
if condition { return a; } else { return b; }
while condition { break; }
for index in 0 .. limit { continue; }
```

Only `//` and `///` comments are supported, not block comments.
Conditions must be Bool. Range endpoints have one integer type, are evaluated
once, and the range excludes the end. `break;` and `continue;` target the
nearest loop. Every function path must return or diverge.

## Owned Data and Borrows

`Array<T>` requires Copy elements and uses contiguous storage. Nonempty
literals are `[3, 4]`; empty literals require context, e.g.
`var items: Array<I64> = [];`. Index type is USize. Both `items[index]`
and `items[index] = value;` check bounds; writes require a mutable place.

Array and Text values are owned, non-Copy. Owned existing values transfer with
`move value`, after which the old value is unavailable. Fresh values transfer
directly. Live owned locals automatically drop at scope exits and early returns.
Scalars and Copy records can be reused without `move`.

`&Array<I64>` is a shared call-boundary borrow; `&mut Array<I64>` allows
exclusive mutation. Borrow parameters can be forwarded directly to compatible
calls. A local uses `&local` or `&mut local`; mutable borrowing requires `var`.
Borrows cannot be stored or returned; overlapping mutable roots reject.

## Options, Results, and Effects

`Option<T>` has `Some(T)` and `None`; `Result<T,E>` has `Ok(T)` and `Err(E)`.
Constructors need an expected type from an annotation or function return.
Match is exhaustive; arms use blocks and explicit returns as needed:

```l001
match answer {
    Some(value) => { return value; },
    None => { return 0; },
}
```

Owned payload extraction uses `match move value`; Copy payloads can be matched
without consuming ownership. A function returning `Result<T,E>` can use
`callee()?` to extract Ok or return Err with exactly the same E, cleaning up
locals. A Result cannot be accidentally discarded.

External I/O requires a signature effect suffix `!{io}`, after the return type
and before the body. Callers must declare transitive effects. Local allocation
and mutation do not require io.

## Standard Calls for These Tasks

These are free functions, not methods:

| Call | Contract |
| --- | --- |
| `std.array.len(&Array<T>) -> USize` | Current element count, O(1). |
| `std.array.capacity(&Array<T>) -> USize` | Allocated element capacity, O(1). |
| `std.array.clone(&Array<T>) -> Array<T>` | Independent deep storage copy, O(n). |
| `std.array.push(&mut Array<T>, T) -> Unit` | Append; amortized O(1), worst O(n). |
| `std.array.sort(&mut Array<I64>) -> Unit` | Ascending unstable heapsort, O(n log n) worst time, O(1) auxiliary element storage. Also supports U64, not records. |
| `std.text.byte_len(&Text) -> USize` | UTF-8 byte count, O(1), not character count. |
| `std.fs.read_text(&Text) -> Result<Text, IoError>` | Requires io; missing files, malformed UTF-8 and embedded-NUL paths return Err. |

Text is immutable valid UTF-8 and preserves embedded NUL as data. IoError is a
Copy record with `code: I64`, a host error number on this target. Do not replace
recoverable filesystem errors with panic. Bounds/arithmetic traps are not
catchable Results.

Text does not support indexing: `text[index]` and `path[index]` are invalid,
even when the index is USize. There is no implicit Text-to-Array conversion.
`std.fs.read_text` already rejects embedded-NUL paths with `IoError { code: 22 }`
(EINVAL on this target), before opening a file; do not scan the path yourself.
NUL bytes in successfully decoded file contents remain valid Text data and
are included by `std.text.byte_len`. Propagate the filesystem Result with `?`
or exhaustive matching; the runtime performs the path and UTF-8 validation.

This reference does not promise general language, platform,
performance, or proof completeness.
