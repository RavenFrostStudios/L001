# 0059: std.text byte extraction, search, and checked UTF-8 slicing

Extends [decision 0031](0031-std-text.md) with explicit byte-level inspection,
owned byte extraction, byte search, and checked UTF-8 slicing over shared `&Text`
borrows:

| Call | Result | Cost |
| --- | --- | --- |
| `std.text.byte_at(&Text, USize)` | `Option<U8>` | O(1), zero allocation, never traps |
| `std.text.to_bytes(&Text)` | `Array<U8>` | O(n) copy into independent owned byte array (no heap allocation when empty) |
| `std.text.find_byte(&Text, U8, USize)` | `Option<USize>` | O(n) `memchr` scan from `start`, zero allocation, never traps |
| `std.text.slice_utf8(&Text, USize, USize)` | `Result<Text, Utf8Error>` | O(slice_len) UTF-8 boundary check and owned copy; zero allocation on error |

## Semantics and Safety Boundaries

- **Explicit byte indices, never implicit grapheme/codepoint indexing:** All
  index arguments (`index`, `start`, `end`) are zero-based UTF-8 byte offsets
  matching `std.text.byte_len`. `Text` still does not support `text[i]`
  subscripting (`indexing requires Array<T>`).
- **`byte_at`:** Returns `Some(byte)` when `index < byte_len`, otherwise `None`.
- **`find_byte`:** Searches for the first occurrence of `needle` at or after
  `start` (`start < byte_len`); returns `Some(byte_offset)` or `None`. Embedded
  NUL (`0`) bytes are matched accurately via length-bounded `memchr`.
- **`to_bytes`:** Copies all `byte_len` bytes (including embedded NULs) into an
  independent owned `Array<U8>`. Mutating or dropping the returned `Array<U8>`
  cannot alter the source `Text`, and vice versa. Allocation overflow/OOM traps
  with the established Array resource status (`102`).
- **`slice_utf8`:** Half-open byte range `[start, end)`. Succeeds with `Ok(Text)`
  only when `start <= end && end <= byte_len`, neither `start` nor `end` falls on
  a UTF-8 continuation byte (`(byte & 0xC0) == 0x80`), and the slice is valid
  UTF-8. Empty slices at valid UTF-8 boundaries (including `0..0` and `len..len`)
  succeed; empty slices inside multi-byte UTF-8 sequences (e.g., `1..1` in `"λ"`)
  return `Err(Utf8Error.InvalidEncoding)` without allocating or trapping.
- **Cost & IR transparency:** HIR cost summaries and `inspect cost` mark
  `to_bytes` and `slice_utf8` as local allocations (and potential allocation
  traps), while `byte_at` and `find_byte` do not allocate or trap.
- **Evidence scope:** Local Linux x86-64 GCC debug/release and ASan/UBSan checks
  only; modifying `compiler/` and `schemas/capabilities-v1.json` requires
  refreshed external/platform gates before cross-target claims.
