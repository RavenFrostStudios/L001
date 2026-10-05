# Decision 0037: CST formatter

`l001c fmt [PATH]` accepts one `.l001` file or a manifest project, including
the default current project. Project mode visits all `.l001` files under `src/`
in sorted path order. `--check` returns 1 for noncanonical files and never
writes them. The write mode validates every selected source before writing any
of them, then replaces changed files through same-directory temporary files.
Syntax errors and invalid UTF-8 prevent mutation.

The formatter consumes the error-free CST's token and leading-trivia ranges.
It preserves every token's exact spelling and the ordered comment text, while
normalizing whitespace and CRLF line endings to LF outside literal tokens.
One style uses four-space block indentation, one statement or field per line
inside braces, spaces around expression operators, compact generic type
brackets, and one blank line between top-level declarations. Existing comma
and semicolon tokens remain unchanged. Comments retain their order and
contents except a trailing CR that belongs to a line ending. No width-based
reflow is performed; each declaration's formatting is independent of its
neighbors, so an already canonical unrelated declaration stays byte-stable.

Before writing, the driver re-lexes and re-parses the formatted bytes and
requires identical token kinds/spellings and comment kinds/text in order.
This is a syntax-preserving formatter, not a type checker or an AST printer.
It does not enable parsed-but-unsupported semantics. The local counted suite
checks parse/format/parse equivalence, comments and literal bytes, CRLF,
idempotence, check-mode immutability, a small local edit, project traversal,
and malformed-source refusal. It does not establish other M4 commands or
cross-platform parity.
