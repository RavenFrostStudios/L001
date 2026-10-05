# 0032: Console streams and process arguments

All calls below require the caller to declare `!{io}`. The effect checker also
propagates that requirement through calls and recursive groups.

| Call | Result | Stream |
| --- | --- | --- |
| `std.console.print_i64(I64)` | `Unit` | stdout |
| `std.console.print_usize(USize)` | `Unit` | stdout |
| `std.console.print_text(&Text)` | `Unit` | stdout |
| `std.console.eprint_i64(I64)` | `Unit` | stderr |
| `std.console.eprint_usize(USize)` | `Unit` | stderr |
| `std.console.eprint_text(&Text)` | `Unit` | stderr |

Each call writes its value followed by exactly one LF byte and flushes its
stream. Existing newlines inside Text are not removed or normalized. Text is
written by byte length, so embedded NUL is preserved; it is not interpreted
as a C terminator. Numeric output is decimal. A failed write or flush traps
with status 102 and the source line. Separate stdout and stderr pipes do not
promise one total ordering between streams.

`std.process.arg_count() -> USize` counts user arguments, excluding the
executable path. `std.process.arg(index: USize) -> Option<Text>` returns
`Some` with an owned, validated UTF-8 copy for an in-range zero-based index,
and `None` for a missing index, including an out-of-range maximum `USize`.
The source argv buffer remains owned by the OS; Text does not borrow it.
POSIX argument strings cannot contain NUL. Invalid UTF-8 supplied by the OS
is a conservative runtime trap (status 101), not a missing argument; this
`Option` API does not claim a typed decoding error. Windows argument decoding
and platform parity remain separate work.
