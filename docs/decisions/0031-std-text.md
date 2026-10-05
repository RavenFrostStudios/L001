# 0031: std.text calls and checked UTF-8 conversion

The public calls are:

| Call | Result | Cost |
| --- | --- | --- |
| `std.text.byte_len(&Text)` | `USize` | O(1) |
| `std.text.clone(&Text)` | `Text` | O(1), retain only |
| `std.text.equals(&Text, &Text)` | `Bool` | O(1) for different lengths or identical byte storage; otherwise O(n) byte comparison |
| `std.text.concat(&Text, &Text)` | `Text` | O(a+b), one allocation and a+b copied bytes |
| `std.text.from_utf8(&Array<U8>)` | `Result<Text, Utf8Error>` | O(n) validation and copy, one allocation on success |

`Utf8Error` is a reserved Copy enum with the qualified variant
`Utf8Error.InvalidEncoding`. Invalid UTF-8 yields `Err` without allocating a
Text or trapping. Valid input yields `Ok(Text)` with independent owned storage;
mutating or dropping the byte array afterward cannot change the Text. Empty
input is valid, and embedded NUL is retained as data. Allocation failure and
size overflow still trap with the established Text resource status.

Cloning dynamic Text shares immutable bytes by incrementing the owner count;
cloning a literal retains its immortal backing without allocation. Equality
compares byte lengths first, then short-circuits if byte-storage pointers are
identical, and otherwise compares all bytes including NUL. Concatenation always
creates a new owned buffer; repeated concatenation can therefore be quadratic.
All functions accept shared borrows, and no character-indexing API or Unicode
grapheme indexing semantics are implied by `byte_len`.
