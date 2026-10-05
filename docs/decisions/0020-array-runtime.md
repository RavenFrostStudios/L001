# 0020: Unique packed arrays of Copy elements

`Array<T>` is a compiler-supported owned type when `T` is Copy. The C
representation is a typed contiguous `T*` plus byte-independent length and
capacity counters. Empty arrays have a null data pointer, zero length, and
zero capacity; neither indexing nor element access occurs before a bounds
check. Array literals evaluate their elements left to right. Empty literals
require an expected `Array<T>` type; nonempty literals infer from the first
element (numeric literals default to `I64` without context).

`std.array.len(&a)` and `capacity(&a)` are O(1). `push(&mut a, value)` grows
geometrically and is amortized O(1); `reserve(&mut a, additional)` guarantees
capacity for `length + additional` elements without changing length. Both
check integer and byte-size overflow before allocation. `clone(&a)` allocates
independent storage and copies the Copy elements in O(n). `a[index]` and
`a[index] = value` require a `USize` index and trap with source line on an
out-of-bounds access in debug and release modes. Mutable operations require
an initialized mutable place or `&mut Array<T>` parameter.

The MIR verifier checks array layouts, element types, borrow modes, and
operation arity before C emission. Arrays move as unique handles and free
their buffer once at the established cleanup edges, including replacement,
calls, returns, and owned record fields. `Array<Text>`, nested arrays, and
arrays of any other owned element remain unsupported. Allocation/capacity
overflow and OOM trap with status 102; bounds traps use status 101. Test-only
allocation traces and GCC ASan/UBSan fixtures cover empty, growth, clone,
bounds, and drop paths. Source-level byte-array-to-Text conversion is exposed
through `std.text.from_utf8` (decision 0031). Local GCC results do not establish
Clang/LLD parity or complete M2 ownership coverage.
