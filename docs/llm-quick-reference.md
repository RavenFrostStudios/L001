# L001 Quick-Reference for AI Authors

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

Compact, example-dense reference for writing valid L001 on the first attempt.
For full semantics see [reference.md](reference.md); run `l001c capabilities --json`
for machine-readable feature status and `l001c check PATH --diagnostics json` for
fast verification.

## Top 10 Gotchas (vs. Rust / Python / C++)

1. **Unit literal is `()`**, not `unit` (`return Ok(());` or `return;` in `-> Unit`).
2. **No implicit numeric coercions:** `I64` does not coerce to `USize` or `I32`.
   - `for i in 0..32` infers `i: I64`. For array indexing (`USize`), type the bound:
     `let n: USize = 32; for i in 0..n { ... arr[i] ... }`.
   - Convert explicitly: `std.num.to_usize_or_trap(x)` (traps on failure) or
     `std.num.to_usize(x)` (`Result<USize, NumericError>`).
3. **Explicit `move` for owned values:** `Text`, `Array<T>`, `File`, `Tensor`,
   and records/enums containing them require `move x` to transfer ownership.
4. **Owned enums require `match move`:** `match opt` works on Copy `Option<I32>`;
   owned `Option<Text>` / `Result<Tensor, TensorError>` requires `match move opt`.
5. **No partial moves out of records or arrays:**
   - `let s: Text = lines[0];` and `move rec.field` are errors.
   - Borrow elements in place (`&lines[0]`, `&mut grid[0]`), replace (`lines[0] = new_val;`),
     or extract via `std.array.pop(&mut lines)` (`Option<T>`).
6. **No stored borrows / no lifetime syntax:** `&T` and `&mut T` exist only as
   function parameters and call arguments (never in locals, returns, records,
   enums, or `Array<T>`).
7. **Every `Result` must be handled:** propagate with `?` (exact same error type
   `E`, or `Option<T>?` in `Option`-returning functions), consume with `match` / `match move`, or call
   `std.discard_result(res, "reason")`.
8. **Effects are explicit and transitive:** functions calling `std.console.*`,
   `std.process.*`, `std.env.*`, `std.fs.*`, or `std.io.*` must declare `!{io}`; calling `extern "C"`
   requires `!{ffi}`; combine as `!{io, ffi}`.
9. **No local shadowing:** an inner variable or match binding cannot reuse a name
   already visible in the enclosing function scope.
10. **Single-file vs. project modules:** single-file programs (`l001c build foo.l001`)
    do not use `import` or `pub fn`. Multi-module projects use `l001.toml` + `src/`,
    explicit `import mod;`, `pub` visibility, and qualified names (`mod.item`).

## Core Syntax Cheat Sheet

```l001
module example;

const LIMIT: USize = 4;

record Entry {
    name: Text,
    values: Array<F64>,
}

enum Status {
    Ready(Text),
    Failed(I32),
}

fn demo(path: &Text) -> Result<I32, IoError> !{io} {
    // Immutable let vs mutable var
    var lines: Array<Text> = ["alpha", "beta"];
    std.array.push(&mut lines, "gamma");
    lines[0] = std.text.concat(&lines[0], &"!");

    // Match expression (Copy or owned via `match move`)
    let msg: Text = match move std.array.pop(&mut lines) {
        Some(word) => move word,
        None => "empty",
    };

    // Bounded streaming File I/O with deterministic drop + explicit close
    var f: File = std.fs.open_write(path)?;
    let bytes: Array<U8> = std.text.to_bytes(&msg);
    let _written: USize = std.fs.write_chunk(&mut f, &bytes)?;
    std.fs.flush(&mut f)?;
    std.fs.close(move f)?;

    return Ok(0);
}
```

## Built-in Types and Standard Modules

- **Scalars (Copy):** `Unit` (`()`), `Bool` (`true`/`false`), `I8/I16/I32/I64`,
  `U8/U16/U32/U64`, `USize`, `F32`, `F64`. Checked integer arithmetic traps on
  overflow/div-zero; use `std.num.wrapping_{add,sub,mul}` for modular wrap.
- **Owned values:** `Text` (UTF-8), `Array<T>` (any non-borrow `T`),
  `Map<K, V>` (insertion-order hash map; `K` is `Text`/`Bool`/integer, `V` is any non-borrow type),
  `Json` (cloneable RFC 8259 JSON tree handle), `File` (move-only streaming handle),
  `Tensor` (move-only 2D CPU `F64`/`F32` autodiff handle).
- **Built-in sums & errors:** `Option<T>` (`Some`/`None`), `Result<T, E>` (`Ok`/`Err`),
  `IoError { code: I64 }`, `NumericError.{InvalidFormat,OutOfRange,NonFinite}`,
  `Utf8Error.InvalidEncoding`, `TensorError.{ShapeMismatch,DtypeMismatch,InvalidShape,InvalidOperation,OutOfMemory,NoGradient,DeviceUnavailable,DeviceMismatch,DeviceExecutionFailed}`,
  `JsonKind.{Null,Boolean,Number,String,List,Object}`,
  `JsonError.{InvalidSyntax,UnexpectedEof,InvalidNumber,InvalidEscape,DepthLimitExceeded,TrailingTokens,OutOfMemory}`.
- **`std.text`:** `byte_len`, `clone`, `equals`, `concat`, `from_utf8`, `to_bytes`,
  `byte_at`, `find_byte`, `slice_utf8` (half-open UTF-8 byte range).
- **`std.array`:** `len`, `capacity`, `push`, `pop`, `reserve`, `extend`
  (`&mut dst, &src` bulk append; rejects non-cloneable handles), `clone`
  (deep clone; rejects non-cloneable handles), `sort` (`I64`/`U64` only).
- **`std.map`:** `new()` (typed context required), `len`, `contains`, `get`
  (`Option<V>`, clones owned `V`), `insert` (returns previous `Option<V>`),
  `remove` (moves out `Option<V>`, preserves insertion order), `keys`
  (`Array<K>` in insertion order), `clone`, `clear`. Lookup keys take `&Text`
  for `Text` keys or `K` by value for Copy keys.
- **`std.json`:** `parse(&Text) -> Result<Json, JsonError>`, `stringify(&Json) -> Text`,
  `null`, `from_{bool,i64,f64,text,array,object}`, `clone`, `kind`, `len`,
  `as_{bool,i64,f64,text}`, `get_{index,key}`, `keys`, `to_{array,object}`.
- **`std.num`:** `parse_<int>`, `to_<int>`, `to_<int>_or_trap`, `format_<num>`,
  `wrapping_{add,sub,mul}`.
- **`std.fs` (`!{io}`):** `read_bytes`, `read_text`, `write_bytes`, `write_text`,
  `open_read`, `open_write`, `read_chunk`, `write_chunk`, `flush`, `close`.
- **`std.console` (`!{io}`):** `{print,eprint}_{i64,usize,text}`.
- **`std.process` (`!{io}`):** `arg_count()`, `arg(USize) -> Option<Text>`.
- **`std.tensor`:** `from_f64/from_f32`, `add`, `sub`, `mul`, `matmul`, `add_bias`,
  `scale`, `tanh`, `relu`, `sum`, `mean`, `mse_loss`, `softmax_ce_loss`, `backward`,
  `zero_grad`, `sgd_step`, `adamw_step`, `grad_norm`, `clip_grad_norm`, `rows`,
  `cols`, `is_f64`, `gpu_available`, `is_gpu`, `to_gpu`, `to_cpu`,
  `to_f64/to_f32`, `grad_f64/grad_f32`, `item_f64/item_f32`, `argmax_row`.
  Use `--tensor-backend <cpu|simd|blas|cuda>` (`cuda` uses explicit `to_gpu`/`to_cpu`
  transfers with zero hidden host/device copies and fails closed on CPU-only hosts).
- **`extern "C"` (`!{ffi}`):** accepts scalars, `Unit` return, nonempty plain
  scalar records, and scoped `&Array<S>` / `&mut Array<S>` views
  (`l001_slice_const_<s>` / `l001_slice_mut_<s>` `{ data, length }` without capacity).
- **`export "C" fn` (`--c-lib shared|static`, `emit --kind c-lib|c-header`):**
  exports reentrant C ABI functions with a generated `<out>.h` header (no `main`
  required); accepts scalars, `Unit` return, plain scalar records, and read-only
  `&Array<S>` (`l001_slice_const_<s>`) views.
- **Native tests (`test "name" [!{io}] { ... }`, `std.assert(cond, &msg)`, `l001c test`):**
  run isolated unit tests on single files or manifest projects with `--filter`,
  `--json`, and `--incremental` (skips tests in modules whose transitive source
  dependencies have not changed).
- **`std.io` (`!{io}`, `IoMock` RAII handle):** `mock_begin() -> IoMock`,
  `mock_set_{file,env,cwd,args}`, `mock_{stdout,stderr,get_file}` swap active
  `std.console.*`, `std.fs.*`, `std.env.*`, and `std.process.*` to an isolated
  in-memory sandbox that nests and restores host I/O deterministically on drop.

## Recommended Agent Workflow

1. Check capabilities once: `l001c capabilities --json`
2. Type-check edits fast: `l001c check PATH --diagnostics json`
3. Inspect symbols/layouts/cost when editing existing code:
   `l001c inspect symbol|callers|layout|cost NAME PATH --json`
4. Format before finalizing: `l001c fmt PATH`
5. Build native binary: `l001c build PATH -o OUT --cc gcc [--release]`
