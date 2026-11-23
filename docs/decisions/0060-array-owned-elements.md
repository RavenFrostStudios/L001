# 0060: Owned elements in Array<T>

Extends [decision 0030](0030-std-array.md) so `Array<T>` stores any valid
non-borrow value type `T`, including `Text`, nested `Array<U>`, owned records,
and owned enums (`Option<T>`, `Result<T, E>`, user enums).

## Semantics and Ownership Rules

1. **Element type restrictions:**
   - Copy and owned value types are allowed in `Array<T>`.
   - Borrow types (`&T`, `&mut T`) cannot be stored in `Array<T>` (`borrow type
     cannot be stored in a generic payload`).
   - Recursive nominal cycles through `Array<T>` (e.g. `record Node { children:
     Array<Node> }`) remain rejected as recursive inline layout in both the
     frontend and MIR verifier.

2. **Element access without partial moves:**
   - Reading an owned element by value (`let x = a[i];` or `move a[i]`) is
     rejected (`partial array moves are not supported`); MIR `ArrayGet` rejects
     owned result types.
   - Owned elements are accessed in place via checked shared or mutable element
     borrows (`&a[i]`, `&mut a[i]`, `&a[i].field`, `&mut a[i].field`), lowered
     to verified MIR `IndexBorrow` (`Array_T_ref` / `Array_T_ref_mut`) with
     bounds traps (`exit 101`).
   - Conservative root-overlap checks apply to the array root, rejecting
     reallocation-invalidating calls such as
     `std.array.push(&mut a, std.text.concat(&a[0], &"!"))`.
   - Reading a Copy field through an indexed owned record (`items[i].count`)
     lowers via `IndexBorrow` + `FieldBorrow` + `Deref` without copying or
     moving the enclosing owned element.

3. **Mutation, extraction, cloning, and cleanup:**
   - `a[i] = rhs` evaluates `a`, `i`, and `rhs` (including any reads of `&a[i]`
     inside `rhs`), bounds-checks `i`, stores `rhs`, and drops the replaced
     element afterwards (`RHS-before-drop`).
   - `items[i].field = rhs` holds `rhs` in flight across index evaluation so
     early `?` propagation drops `rhs` cleanly without leaking, then drops the
     replaced owned field before storing `rhs`.
   - `std.array.push(&mut a, value)` moves `value` into the array;
     `std.array.pop(&mut a)` returns owned `Option<T>` (`Some(elem)` or `None`),
     extracted via consuming `match move`.
   - `std.array.clone(&a)` performs recursive deep cloning via compiler-generated
     `l001_clone_<TypeId>` helpers (refcount-retaining `Text`, freshly
     allocating nested `Array<U>`, and cloning owned record fields / active enum
     variant payloads). Mutating a clone cannot alter the original.
   - Dropping `Array<T>` with owned `T` drops elements in reverse index order
     (`length - 1` down to `0`) before freeing the backing buffer.
   - `std.array.sort` remains restricted to `Array<I64>` and `Array<U64>`.

## Evidence Scope

Verified locally on Linux x86-64 GCC (debug, release, and ASan/UBSan) via
`tests/array_owned.sh` and existing suites. Because `compiler/` and
`schemas/capabilities-v1.json` changed, cross-target Clang/LLD, Windows, and
clean-checkout CI claims require fresh external gates.
