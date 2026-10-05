# 0013: Named Copy records

Status: accepted for A14 on the local GCC fallback path. This is a partial
M2 slice, not completion of M2 ownership or aggregates.

Records have nominal identity by declaration name within the current
single-file module. Fields have declared types. A constructor must provide
every field exactly once; unknown, duplicate, missing, and mismatched fields
are errors. Constructor values are checked and lowered in source order.
Field reads work on record values, including nested records and function
results. Assignment to a whole mutable record local is supported; field
assignment remains gated.

All currently accepted fields are scalar Copy values or other Copy records/enums.
Copy eligibility is derived transitively. Inline recursive layouts are
rejected; owned Text/Array fields, moves, borrows, and cleanup belong to
later M2 work. MIR carries record values and explicit construct/field
operations. Generated C uses inline structs and by-value copies, with no
heap box for eligible records. Empty records use a private byte field to
remain valid C17. Record ABI is private to this compiler version.
