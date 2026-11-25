# Decision 0071: `std.text` Search, Trim, and Split Utilities

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Status

Implemented and verified locally on Linux x86-64 GCC 13 (`tests/std_text_utils.sh`, suite 99).

## Context

`std.text` previously provided `clone`, `equals`, `concat`, `byte_len`,
`from_utf8`, `to_bytes`, `byte_at`, `find_byte`, and `slice_utf8`. Everyday CLI
argument parsing, config/CSV parsing, and pure-L001 text tokenizers need five
standard, UTF-8-preserving string operations without hand-written byte loops.

## Decision

Add five pure operations to `std.text` (zero `!{io}` effect):

1. `std.text.starts_with(haystack: &Text, prefix: &Text) -> Bool` — zero-allocation byte-prefix check (exact UTF-8 prefix check because valid UTF-8 is self-synchronizing).
2. `std.text.ends_with(haystack: &Text, suffix: &Text) -> Bool` — zero-allocation byte-suffix check.
3. `std.text.contains(haystack: &Text, needle: &Text) -> Bool` — zero-allocation substring check (empty `needle` returns `true`).
4. `std.text.trim(source: &Text) -> Text` — allocates and returns a copy with leading and trailing ASCII whitespace (`' '`, `'\t'`, `'\n'`, `'\r'`) stripped while preserving internal bytes (including NUL) and all multi-byte UTF-8 sequences.
5. `std.text.split(source: &Text, delim: &Text) -> Array<Text>` — allocates an owned `Array<Text>` of substrings:
   - Non-empty `delim`: splits left-to-right on every non-overlapping match, preserving empty leading/middle/trailing segments (`split("a,,b", ",") -> ["a", "", "b"]`, `split("", ",") -> [""]`).
   - Empty `delim` (`""`): splits into individual UTF-8 scalar codepoints (`split("a日😀", "") -> ["a", "日", "😀"]`, `split("", "") -> []`), keeping the function total and UTF-8 valid.

## Consequences

- `inspect cost` reports `starts_with`, `ends_with`, and `contains` as zero-allocation, and `trim` and `split` as `allocation`.
- `Array<Text>` returned by `split` participates in automatic recursive element drop (`ADR 0060`), verified leak-free under ASan/UBSan `-O0`/`-O2`.
- Capability `std_text_search_trim_and_split` is published in lockstep across `compiler/capabilities.hpp`, `schemas/capabilities-v1.json`, and `docs/feature-map.json`.
