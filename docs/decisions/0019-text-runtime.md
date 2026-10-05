# 0019: Length-aware Text runtime

`Text` is an immutable pointer/byte-length handle with an optional allocation
owner. Literals point to immortal static UTF-8 bytes. Concatenation checks
length arithmetic, allocates one contiguous owner and byte buffer, and copies
both inputs in source order. It is O(a+b). `std.text.clone(&value)` retains
the owner in O(1), or copies an immortal handle without allocation. Equality
compares lengths and bytes in O(n); `byte_len` is O(1). Embedded NUL is data,
never a terminator.

The four source intrinsics take shared `&Text` arguments. Clone and concat
return fresh owned handles. MIR has a typed Text operation verified before C
emission; temporary borrows are released after the operation. Normal cleanup
decrements the owner once per live handle and frees on the last release.
Test-only allocation/drop traces verify this across moves and function calls.

The generated runtime has a checked pointer/length UTF-8 constructor used by
internal callers. It traps on malformed encodings with status 101. The public
`std.text.from_utf8(&Array<U8>)` API instead returns a typed failure before
allocation; see decision 0031. Allocation-size overflow, OOM, and refcount overflow trap
with status 102 and a source line; test-only macros inject OOM and a low
refcount ceiling. Traps do not promise cleanup. Local GCC debug/release
tests do not establish Clang/LLD parity or full M2 ownership coverage.
