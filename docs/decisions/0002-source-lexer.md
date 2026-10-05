# Source and lexer decisions

- Each `SourceSnapshot` owns immutable source bytes, a path, and line starts at UTF-8 byte offsets. Human columns are currently one-based byte columns; versioned JSON diagnostics are documented in decision 0036.
- UTF-8 validation runs before lexing. Invalid starters identify one byte; invalid continuation bytes identify that byte; malformed complete scalar sequences identify the whole sequence; truncation identifies the available suffix.
- Tokens retain exact source spelling and byte spans. Trivia retains whitespace, `//` comments, and `///` documentation comments, with token-leading trivia ranges for future formatting.
- The lexer recognizes baseline punctuation, decimal and `0x` integer literals, decimal floats, Text literals, and future reserved words. Floats, Text expressions, and most parsed baseline forms remain unsupported by the M0 checker.
- Limits are 8 MiB per source, 64 KiB per token, and 100000 non-end tokens. Excess input fails with a bounded diagnostic before parser or backend work.
- The lexer decodes Text escapes into valid UTF-8 bytes, including embedded NUL. Runtime `Text` ownership and standard-library behavior are still M2/M3 work.
