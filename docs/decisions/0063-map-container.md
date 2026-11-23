# Decision 0063: Deterministic Insertion-Order `Map<K, V>` Container

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Context

L001 had `Array<T>` for indexed sequences (including owned elements as of
[decision 0060](0060-array-owned-elements.md)), but lacked a built-in associative
map container. Structured data formats such as JSON objects, configuration
tables, lookup indexes, and symbol/feature maps require deterministic key-value
storage with explicit ownership and zero hidden GC.

## Decision

Add built-in owned generic container `Map<K, V>` with deterministic
insertion-order semantics and explicit `std.map.*` operations:

- **Key types (`K`)**: `Text`, `Bool`, or any fixed-width/pointer-sized integer
  (`I8/I16/I32/I64`, `U8/U16/U32/U64`, `USize`). Floats, `Unit`, borrows,
  aggregates, and handles are rejected as keys.
- **Value types (`V`)**: any non-borrow value type, including Copy scalars,
  records, enums, `Text`, `Array<T>`, nested `Map<K2, V2>`, and non-cloneable
  owned handles (`File`, `Tensor`).
- **Ownership and cloning**:
  - `Map<K, V>` is always an owned type with deterministic reverse-order entry
    destruction on drop.
  - `std.map.new()` requires expected `Map<K, V>` type context (rejects
    ambiguous untyped calls with `L001-TYPE-AMBIGUOUS`).
  - `std.map.insert(&mut m, key, value) -> Option<V>` moves `key` and `value`
    into the map, returning `Some(old_value)` on overwrite (dropping the
    incoming duplicate `Text` key) or `None` on fresh insertion.
  - `std.map.remove(&mut m, lookup_key) -> Option<V>` removes the entry, drops
    an owned key, moves `V` out (supporting move-only `File`/`Tensor` values),
    and preserves insertion order of remaining entries.
  - `std.map.get(&m, lookup_key) -> Option<V>` and `std.map.clone(&m) -> Map<K, V>`
    clone `V` when `V` is owned and are rejected at compile time when `V` is
    non-cloneable (e.g., `File` or `Tensor`).
  - Lookup keys take `&Text` when `K = Text`, or `K` by value for Copy keys.
  - `std.map.len(&m) -> USize`, `std.map.contains(&m, lookup_key) -> Bool`,
    `std.map.keys(&m) -> Array<K>` (in deterministic insertion order), and
    `std.map.clear(&mut m) -> Unit`.
- **Runtime representation**:
  - Dense parallel `keys` and `values` arrays preserve deterministic insertion
    order, paired with a power-of-two open-addressing `buckets` hash table
    using FNV-1a (for `Text` bytes) and SplitMix64 (for integer/`Bool` keys)
    with tombstones and load-factor rehashing at 70%.
  - Fixed private ABI layout (`56` bytes, alignment `8` on 64-bit targets),
    verified by `_Static_assert` and exposed through `inspect layout`.
  - Rejected at `extern "C"` boundaries (`L001-FFI-001`).

## Verification

Verified by `tests/map_runtime.sh` (debug, release, ASan/UBSan `-O0`/`-O2` with
leak detection, formatter check, layout inspection, and negative diagnostics).
