# 0033: Local filesystem byte and Text I/O

The filesystem calls require `!{io}` and take shared borrows:

| Call | Result |
| --- | --- |
| `std.fs.read_bytes(&Text)` | `Result<Array<U8>, IoError>` |
| `std.fs.read_text(&Text)` | `Result<Text, IoError>` |
| `std.fs.write_bytes(&Text, &Array<U8>)` | `Result<Unit, IoError>` |
| `std.fs.write_text(&Text, &Text)` | `Result<Unit, IoError>` |

`IoError` is a reserved Copy record `{ code: I64 }`. `code` is the positive
host `errno` value on this Linux target. Missing files yield `ENOENT`; an
embedded NUL in a Text path yields `EINVAL` before any OS path call, so a
prefix cannot accidentally be opened. `read_text` rejects malformed UTF-8
with `EILSEQ`. Other open, read, write, flush, close, path-allocation and
buffer-allocation failures return `Err` with their OS or resource code. No
operation interprets a Text payload's embedded NUL as a terminator.

Byte reads grow one contiguous owned array and preserve every byte, including
NUL and invalid UTF-8. Text reads validate before constructing owned Text.
Successful writes use binary mode and preserve exact bytes without adding a
newline. Writes are not atomic: a failure after opening may leave a partial
file, and successful writes replace existing file content. Callers that need
atomic replacement must provide it outside this baseline API. Filesystem
calls do not perform network resolution; the local GCC fixtures create paths
only in a temporary directory. Windows path decoding and Clang/LLD parity
remain separate gates.
