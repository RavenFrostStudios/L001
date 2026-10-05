# 0023: Target-specific aggregate layout metadata

MIR now carries computed size, alignment, and offsets for records, enums, and
`Array<T>` under the private `c17-pointer64-align8-v1` model. The model assumes
8-bit bytes; 8-byte pointers, `size_t`, `I64`, `U64`, and `F64` alignment; and
natural 1/2/4/8-byte scalar alignment. `Unit` and `Bool` occupy one byte.
`Text` and `Array<T>` handles are three pointer-width fields (24 bytes,
alignment 8). Empty records and zero-payload enum variants use a one-byte C
placeholder because C17 has no zero-size struct. Fields preserve declaration
order and use natural alignment. Enums use a `uint32_t` tag followed by a union
of variant structs, rounded to the strictest payload alignment.

The MIR verifier recomputes and compares metadata, rejects recursion and
non-Copy array elements, and rejects a stale or different model label. The C
emitter uses fixed-width integer types where applicable, emits `_Static_assert`
checks for scalar, Text, record, enum, and array layouts, bounds-checks enum
tags before matching, and checks the selected variant before reading a payload.
An invalid tag traps; unused variant payloads are not read by generated match
code. Compiler-generated C carries a private target-model label.

`tests/layout.sh` is registered in `tests/all.sh`. Its GCC debug/release probe
compiles generated C, independently asserts concrete sizes and offsets for
nested records, a tagged enum, and `Array<Packet>`, then exercises an inactive
payload and an invalid tag. Direct MIR tests cover computed metadata and stale
metadata rejection. Recursive record/enum and `Array<Text>` source fixtures
must fail before C emission with source-spanned diagnostics.

This is local Linux x86-64 GCC evidence only. The model is neither a stable
public language ABI nor a promise that every C compiler or target uses these
layouts. Clang/LLD and Windows target support require their separate gates;
the separate M2 sanitizer gate remains pending.
