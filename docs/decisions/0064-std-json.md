# Decision 0064: Checked RFC 8259 `std.json` Module and `Json` Value Type

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Context

L001 forbids recursive value aggregates (`recursive aggregate layout` in MIR),
so a recursive JSON document cannot be represented as a plain value-level enum
without heap indirection. At the same time, real-world CLI, configuration,
benchmark, and agent tooling workflows need checked UTF-8 RFC 8259 JSON parsing
and serialization with explicit ownership and clean interoperability with
`Array<T>` and `Map<K, V>`.

## Decision

Add built-in owned cloneable handle `Json`, Copy enums `JsonKind` and
`JsonError`, and the pure `std.json.*` standard module backed by an in-repo C17
runtime (`compiler/json_runtime.hpp`, conditionally emitted only when `Json` is
used):

- **Types**:
  - `Json`: owned, deep-cloneable opaque handle (`8` bytes, alignment `8`)
    supporting storage in `Array<Json>`, `Map<Text, Json>`, `Option<Json>`,
    `Result<Json, JsonError>`, and owned user aggregates. Rejected at
    `extern "C"` boundaries (`L001-FFI-001`).
  - `JsonKind`: Copy enum (`Null`, `Boolean`, `Number`, `String`, `List`,
    `Object`), matched with qualified variants (`JsonKind.Object`).
  - `JsonError`: Copy enum (`InvalidSyntax`, `UnexpectedEof`, `InvalidNumber`,
    `InvalidEscape`, `DepthLimitExceeded`, `TrailingTokens`, `OutOfMemory`),
    matched with qualified variants (`JsonError.DepthLimitExceeded`).
- **Operations (`std.json.*`)**:
  - Parsing & serialization: `parse(&Text) -> Result<Json, JsonError>` (strict
    RFC 8259, exact `I64` preservation, UTF-16 surrogate pair decoding, max
    nesting depth 64, deterministic insertion-order object keys),
    `stringify(&Json) -> Text` (compact RFC 8259 output).
  - Constructors: `null()`, `from_bool(Bool)`, `from_i64(I64)`,
    `from_f64(F64) -> Result<Json, JsonError>` (rejects `NaN`/`Inf`),
    `from_text(&Text)`, `from_array(Array<Json>)`, `from_object(Map<Text, Json>)`,
    `clone(&Json)`.
  - Typed extraction & interop: `kind(&Json) -> JsonKind`, `len(&Json) -> USize`,
    `as_bool(&Json) -> Option<Bool>`, `as_i64(&Json) -> Option<I64>`,
    `as_f64(&Json) -> Option<F64>`, `as_text(&Json) -> Option<Text>`,
    `get_index(&Json, USize) -> Option<Json>`,
    `get_key(&Json, &Text) -> Option<Json>`, `keys(&Json) -> Array<Text>`,
    `to_array(&Json) -> Option<Array<Json>>`,
    `to_object(&Json) -> Option<Map<Text, Json>>`.
- **Safety**:
  - Iterative worklist teardown, deep cloning, and serialization avoid C-stack
    overflow regardless of programmatic tree depth; parser enforces nesting
    depth `<= 64`.

## Verification

Verified by `tests/std_json.sh` (debug, release, ASan/UBSan `-O0`/`-O2` with
leak detection, adversarial malformed JSON inputs, `Array`/`Map` interop,
formatter check, and negative compile diagnostics).
