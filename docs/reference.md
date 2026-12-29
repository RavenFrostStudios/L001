# L001 0.1 Local Reference

This is the current executable subset on the Linux x86-64 C17/GCC development
path. The [approved design](../RFS_AI_Language_Codex_Astra_Design_v0_1.md)
describes a larger baseline. The [capability report](../schemas/capabilities-v1.json)
is the machine-readable status snapshot; [grammar.ebnf](grammar.ebnf) describes
syntax, including productions that the checker may conservatively reject.
Parsing is not a promise of executable semantics. The [feature map](feature-map.json)
connects each reported implemented capability to a section and counted suite.

## Grammar and source

Source is immutable UTF-8. Identifiers are ASCII letters/underscores followed
by ASCII letters/digits/underscores; spelling is case-sensitive. `//` and `///`
comments end at LF, and the lexer retains them and all whitespace as trivia.
There are no block comments. Strings are valid UTF-8 `Text` literals and allow
`\n`, `\r`, `\t`, `\0`, `\\`, `\"`, and `\u{HEX}` (1-6 hex digits). Newlines inside
strings and malformed escapes are errors. Byte spans are half-open. See
[source/lexer decisions](decisions/0002-source-lexer.md) and the
[source fixtures](../tests/source_lexer.sh).

`module path;` starts each file; imports follow it, then declarations. Under a
project `src/`, `src/app/math.l001` declares `module app.math;`; `src/main.l001`
is the entry-path exception. Imports are explicit and names used across modules
remain qualified. Only `pub` declarations are visible to importers. The loader
collects names before bodies, permits forward references, rejects import cycles,
and checks case-folded path collisions. See [module examples](../tests/fixtures/modules/basic/src/main.l001)
and [decision 0024](decisions/0024-modules.md).

| Public syntax | Rule | Counted example |
| --- | --- | --- |
| `fn f(x: I32) -> I32 { ... }`, `return x;` | Parameter and result types are explicit; every path returns or diverges. No overloading. | [scalar functions](../tests/fixtures/scalar/all_scalars.l001) |
| `let x = 1;`, `var y: I32 = 2;`, `y = 3;` | Both bindings initialize immediately; only `var` may be assigned. Assignment is a statement, not an expression. | [bindings](../tests/fixtures/bindings/assignment.l001) |
| `{ ... }` | Blocks create lexical scopes. A visible local/parameter cannot be shadowed; disjoint scopes may reuse names. | [bindings suite](../tests/bindings.sh) |
| `if cond { ... } else { ... }` and `if cond { a } else { b }` | Conditions are Bool; if-expression arms have the same type. Only the selected arm runs. | [conditional fixture](../tests/fixtures/conditional/smoke.l001) |
| `while cond { ... }`, `for i in start .. end { ... }` | `while` rechecks Bool; `for` evaluates endpoints once, left to right, and visits the half-open integer interval. | [loop suite](../tests/loops.sh) |
| `break;`, `continue;` | Targets the nearest loop; outside-loop use and following unreachable statements are errors. | [loop suite](../tests/loops.sh) |
| `match value { pattern => { ... }, ... }` and `match [move] value { pattern => expr, ... }` | Subject runs once. Bool arms must be exhaustive; integer matches need `_`; match expressions unify arm types and drop unmoved owned payloads. | [match suite](../tests/match_const.sh), [match expression fixture](../tests/fixtures/match_expr/ops.l001) |
| `const LIMIT: I32 = 4 + 2;` | Top-level typed scalar folding allows scalar operators and const references, not calls or general evaluation. | [match/const suite](../tests/match_const.sh) |
| `record Pair { left: I32, right: I32 }`, `Pair { right: 2, left: 1 }`, `p.left` | Nominal identity; all fields exactly once; constructor expressions run in written order. Inline recursion rejects. | [record fixture](../tests/fixtures/records/smoke.l001) |
| `enum Choice { One(I32), Empty }`, `Choice.One(4)` | Qualified constructors, positional payloads, nominal types, exhaustive variant matches; inactive payloads are never read. | [enum fixture](../tests/fixtures/enums/smoke.l001) |
| `Option<T>`, `Result<T,E>`, `Some(x)`, `None`, `Ok(x)`, `Err(e)` | Constructors need an expected type; unannotated ambiguous forms reject. Payload Copy status is derived transitively. | [sum fixture](../tests/fixtures/option_result/result.l001) |
| `match move owned { ... }`, `result?` | Consuming match transfers selected owned payload and drops unused payloads; `?` propagates exactly matching error `E` with cleanup. | [Result fixture](../tests/fixtures/question_mark/propagate.l001) |
| `Array<T>`, `[1, 2]`, `[]`, `a[i]`, `&a[i]`, `a[i] = value` | Non-borrow `T` (Copy or owned); empty literal needs context; `i` is USize and checked in both profiles; partial moves reject. | [array fixture](../tests/fixtures/array_runtime/smoke.l001), [owned array fixture](../tests/fixtures/array_owned/text_array.l001) |
| `extern "C" fn twice(x: I32) -> I32 !{ffi};` | Exact C symbol and restricted ABI (scalars, plain records, scoped scalar array views); native definition remains trusted. | [FFI project](../tests/fixtures/c_ffi/project) |

Expressions include literals, names, calls, grouping, field/index access, record
and array construction, unary `! - ~ move & &mut`, binary arithmetic/bitwise/
comparison/Bool operators, if-expressions, match-expressions ([decision 0062](decisions/0062-match-expressions.md)), and postfix `?`. The
[grammar](grammar.ebnf) gives precedence. Comparison chains (`a < b < c`) are
syntax errors, not implied conjunctions. `panic("message")` is a diverging
intrinsic with a literal argument; no catch mechanism exists. The formatter
retains comments and semantic tokens; see [decision 0037](decisions/0037-formatter.md).

## Types and numeric semantics

`Unit` has value `()` and permits `return;`; `Bool` has only `true`/`false`.
Signed `I8/I16/I32/I64`, unsigned `U8/U16/U32/U64`, and `USize` are fixed width
on this target (`USize` is 64-bit). `F32` and `F64` are binary floating types.
Integer literals may be decimal or `0x` hex with underscores only between
digits; decimal floats require a fractional part or exponent. An unsuffixed
integer literal uses expected type or defaults to I64; a float uses expected
F32/F64 or defaults to F64. Out-of-range literals reject, including nonzero
float literals that round to zero. Typed values never implicitly widen/narrow
and overloads are not supported. See [scalar fixture](../tests/fixtures/scalar/all_scalars.l001)
and [decisions 0005](decisions/0005-scalar-types.md),
[0006](decisions/0006-integer-semantics.md), and
[0007](decisions/0007-floating-semantics.md).

| Operation | Defined result or failure | Example |
| --- | --- | --- |
| Integer `+ - *`, unary `-`, `/ %` | Every width checks overflow/underflow and zero division; signed min divided/remaindered by -1 traps. Quotient truncates toward zero; remainder has dividend sign. | [numeric edges](../tests/integer.sh), [constant/runtime consistency](../tests/numeric_consistency.sh) |
| Unsigned `& ^ \| ~ << >>` | Bitwise only on unsigned types. Shift count has the same type and must be below width; left shift is modulo 2^width. | [numeric edges](../tests/integer.sh) |
| `std.num.wrapping_add/sub/mul(a,b)` | Same integer type, modulo 2^width; named operations do not change default checked arithmetic. | [std.num fixture](../tests/fixtures/std_num/smoke.l001) |
| Float `+ - * /`, unary `-` | IEEE-754 NaN, infinity, signed zero; divide by zero does not trap. `%` on floats rejects. Backend disables fast math and FMA contraction. | [float fixture](../tests/fixtures/float/operations.l001) |
| `== != < <= > >=` | Same-type comparisons. NaN is unequal to everything; ordered comparisons with NaN are false; signed zero compares equal. Chains reject. | [float suite](../tests/float.sh) |
| `std.num.to_i32(value)` and other width names | Returns `Result<T, NumericError>`; NaN/infinity are `NonFinite`, out-of-range is `OutOfRange`, finite floats truncate toward zero. | [std.num fixture](../tests/fixtures/std_num/smoke.l001) |
| `std.num.to_i32_or_trap(value)` and other width names | Explicit checked conversion that traps on failure; there is no implicit conversion. | [numeric edges](../tests/integer.sh) |

`std.num` suffixes are `i8/i16/i32/i64/u8/u16/u32/u64/usize`.
`parse_SUFFIX(&Text)` parses strict ASCII decimal (optional sign) to
`Result<T, NumericError>`; malformed bytes, whitespace, underscores, hex,
embedded NUL, and trailing data give `InvalidFormat`; range failures give
`OutOfRange`. `format_SUFFIX(T)` returns decimal Text; `format_f32/f64` use 9/17
significant digits on this runtime. `NumericError` has `InvalidFormat`,
`OutOfRange`, and `NonFinite` variants. Float special-value spelling is
target-runtime-specific. See [decision 0029](decisions/0029-std-num.md).

`std.math` provides pure, zero-allocation IEEE-754 `F64` operations: unary
`sqrt`, `exp`, `ln`, `cos`, `sin`, `abs`, `floor`, `ceil`; binary `pow`,
`min`, `max` (IEEE `fmin`/`fmax`); and `is_finite(F64) -> Bool`. None require
`io` and the driver links `-lm` automatically on POSIX targets. See
[std.math fixture](../tests/fixtures/std_math/ops.l001),
[std.math suite](../tests/std_math.sh), and
[decision 0073](decisions/0073-std-math-f64-primitives.md).

## Evaluation, ownership, and effects

Operands, call arguments, array elements, record fields, and range endpoints
are evaluated exactly once, left to right. `&&` and `||` short-circuit; only a
selected if/match arm executes. MIR makes sequence and control-flow joins
explicit before C emission, avoiding C argument-order ambiguity. The checker
rejects unavailable reads, missing returns, and unreachable statements; a
loop body alone does not establish definite return. See
[evaluation-order fixture](../tests/fixtures/mir/arg_order.l001),
[decision 0009](decisions/0009-conditionals-order.md), and
[decision 0010](decisions/0010-loops.md).

Scalars and aggregates of Copy fields are reusable by value. `Text`,
`Array<T>`, and aggregates containing owned fields are non-Copy. A whole owned
local/parameter moves with `move x`; fresh values transfer directly. Using a
moved value rejects; a moved mutable local may be reinitialized. Partial
record-field moves reject. Owned values drop once at scope exit, return,
break, continue, replacement, or unused consuming-match payload. Drops use
reverse initialization order; replacement evaluates the RHS before dropping
the old value. A trap need not clean up. See
[ownership fixture](../tests/fixtures/m2_matrix/owned_paths.l001),
[decision 0018](decisions/0018-cleanup.md), and
[decision 0021](decisions/0021-question-mark.md).

`&T` and `&mut T` are call-boundary borrows, not storable or returnable values.
Mutable borrows require mutable places; shared borrows may use temporaries.
Borrow roots stay active across complete nested argument evaluation, so two
overlapping mutable roots, or a later move/reallocation of an earlier borrowed
root, reject conservatively even when distinct fields might be disjoint. See
[borrow fixture](../tests/fixtures/borrows/smoke.l001) and
[decision 0017](decisions/0017-borrows.md).

`!{io, ffi}` declares external effects. Missing declarations reject, including
across recursive call groups; a callee's declared effects are required even if
its current body does not exercise them. Local allocation, mutation, and trap
sites are reported separately, not as external effects. An empty effect set
does not promise no cost, no trap, termination, or mathematical purity.
`extern "C"` requires `ffi` and is a trust boundary. See
[effect fixture](../tests/fixtures/effects/recursive.l001) and
[decision 0025](decisions/0025-effects.md).

## Owned data and standard library

`Text` is immutable, valid UTF-8, and byte-length aware; NUL is data. Literal
backing is immortal; dynamic Text is reference-counted. `std.text.byte_len(&t)`
is O(1), `clone(&t)` is an O(1) retain, `equals(&a,&b)` is O(1) for length or
storage-identity shortcut and O(n) otherwise, and `concat(&a,&b)` allocates
and copies O(a+b). `from_utf8(&Array<U8>)` validates and copies into a fresh
Text, returning `Result<Text, Utf8Error>` with `InvalidEncoding` on malformed
bytes. `std.text.byte_at(&t, index)` returns `Option<U8>` in O(1),
`std.text.find_byte(&t, needle, start)` returns `Option<USize>` in O(n),
`std.text.to_bytes(&t)` copies raw bytes into an owned `Array<U8>`, and
`std.text.slice_utf8(&t, start, end)` returns `Result<Text, Utf8Error>` on
valid half-open UTF-8 byte boundaries (rejecting out-of-bounds, reversed, or
mid-codepoint indices without allocating). `std.text.starts_with(&h, &p)`,
`ends_with(&h, &s)`, and `contains(&h, &n)` return `Bool` without allocating;
`std.text.trim(&t)` strips leading and trailing ASCII whitespace into a new
`Text`; `std.text.split(&t, &delim)` returns `Array<Text>` splitting on
non-overlapping delimiter matches (or into UTF-8 scalar codepoints when `delim`
is empty). No character/grapheme indexing API
is implied. See [Text fixture](../tests/fixtures/std_text/unicode_nul.l001),
[slicing fixture](../tests/fixtures/std_text_slicing/ops.l001),
[text utilities fixture](../tests/fixtures/std_text/utils.l001),
[text utilities suite](../tests/std_text_utils.sh),
[decision 0031](decisions/0031-std-text.md),
[decision 0059](decisions/0059-std-text-slicing.md), and
[decision 0071](decisions/0071-std-text-search-trim-and-split.md).

`Array<T>` uses contiguous storage for any non-borrow value type `T` (Copy
scalars/aggregates, `Text`, nested `Array<U>`, owned records, and owned enums).
Borrows cannot be stored in `Array<T>`, and partial moves out of an owned array
(`let x = a[i]`) are rejected; access owned elements via `&a[i]`, `&mut a[i]`,
`a[i] = rhs` (evaluating `rhs` before dropping the replaced element), or
`pop(&mut a)` (returning `Option<T>`). Dropping an owned-element array drops
elements in reverse index order before freeing the buffer.
`std.array.len/capacity(&a)` are O(1); `push(&mut a, value)` is amortized O(1),
worst O(n) growth; `pop(&mut a)` is O(1) and returns `Option<T>`;
`reserve(&mut a, additional)` guarantees room for `len + additional`, O(1)
without growth or O(n) with it; `extend(&mut dst, &src)` reserves once and
appends all elements of `src` (via `memcpy` for Copy elements or deep clone for
cloneable owned elements, rejecting non-cloneable handles and self-aliasing);
`clone(&a)` deep-clones owned elements into
independent storage (O(n) for Copy/Text elements, proportional to nested size
for nested arrays). `sort(&mut a)` is ascending, deterministic, unstable
heapsort only for I64/U64, O(n log n) worst-case time and O(1) auxiliary element
storage. Capacity growth is geometric but exact capacity is not promised. See
[array fixture](../tests/fixtures/std_array/growth.l001),
[owned array fixture](../tests/fixtures/array_owned/text_array.l001),
[decision 0030](decisions/0030-std-array.md), and
[decision 0060](decisions/0060-array-owned-elements.md).

`Map<K, V>` is a built-in owned associative container with deterministic
insertion order. Key type `K` must be `Text`, `Bool`, or an integer scalar;
value type `V` may be any non-borrow value type (Copy scalars/aggregates,
`Text`, `Array<T>`, nested `Map<K2, V2>`, or move-only handles such as `File`
and `Tensor`). Lookup operations take `&Text` for `Text` keys or `K` by value
for Copy keys. `std.map.new()` constructs an empty map from expected type
context; `len(&m)` is O(1); `contains(&m, k)` and `get(&m, k)` (`Option<V>`,
cloning owned `V` and rejected for non-cloneable `V`) are expected O(1);
`insert(&mut m, k, v)` returns `Option<V>` (previous value on overwrite,
dropping duplicate `Text` keys) in amortized O(1); `remove(&mut m, k)` returns
`Option<V>` by move while preserving insertion order of remaining entries;
`keys(&m)` returns `Array<K>` in insertion order; `clone(&m)` deep-clones
cloneable maps; `clear(&mut m)` drops all entries in reverse insertion order.
See [map fixture](../tests/fixtures/map_runtime/ops.l001) and
[decision 0063](decisions/0063-map-container.md).

`Json` is a built-in owned, deep-cloneable handle for checked RFC 8259 JSON
values (`JsonKind` classifies `Null`, `Boolean`, `Number`, `String`, `List`, and
`Object`; `JsonError` reports `InvalidSyntax`, `UnexpectedEof`, `InvalidNumber`,
`InvalidEscape`, `DepthLimitExceeded`, `TrailingTokens`, and `OutOfMemory`).
`std.json.parse(&Text)` returns `Result<Json, JsonError>` with bounded nesting
depth (64), exact `I64` integer preservation, UTF-16 surrogate pair decoding,
and deterministic key insertion order; `std.json.stringify(&Json)` produces
compact UTF-8 JSON `Text`. Floating negative zero round-trips as `-0`.
Reading that token with `as_f64` preserves its sign, while `as_i64`
returns integer zero. Constructors (`null`, `from_bool`, `from_i64`,
`from_f64`, `from_text`, `from_array`, `from_object`, `clone`) and extractors
(`kind`, `len`, `as_bool`, `as_i64`, `as_f64`, `as_text`, `get_index`,
`get_key`, `keys`, `to_array`, `to_object`) bridge directly with `Array<Json>`
and `Map<Text, Json>`. See [JSON fixture](../tests/fixtures/std_json/ops.l001)
and [decision 0064](decisions/0064-std-json.md).

`std.console.print_i64(I64)`, `print_usize(USize)`, and `print_text(&Text)`
return Unit and write stdout. `std.console.eprint_i64(I64)`,
`eprint_usize(USize)`, and `eprint_text(&Text)` return Unit and write stderr.
Each writes one trailing LF and flushes its stream; Text bytes,
including NUL, are preserved. `std.process.arg_count()` excludes argv[0];
`arg(USize)` returns a zero-based `Option<Text>` copy or `None`. All require
`io`. See [console/process fixture](../tests/fixtures/console_process/streams.l001)
and [decision 0032](decisions/0032-console-process.md).

`std.env.get(&name)` returns `Option<Text>` (`None` when unset or when `name`
is empty or contains NUL/`=`; validates UTF-8 like `std.process.arg`), and
`std.env.current_dir()` returns `Result<Text, IoError>` (`EILSEQ` on malformed
UTF-8); both require `io`. Pure lexical path helpers in `std.path` require no
`io` effect and perform no filesystem syscalls: `std.path.join(&base, &child)`
returns `Text`, `std.path.is_absolute(&path)` returns `Bool` without
allocating, and `std.path.file_name(&path)`, `std.path.parent(&path)`, and
`std.path.extension(&path)` return `Option<Text>`. See
[env/path fixture](../tests/fixtures/env_path/smoke.l001),
[env/path suite](../tests/std_env_path.sh), and
[decision 0069](decisions/0069-std-env-and-std-path.md).

`std.fs.read_bytes/read_text(&path)` return `Result<Array<U8>, IoError>` and
`Result<Text, IoError>`; `write_bytes(&path,&bytes)` and
`write_text(&path,&text)` return `Result<Unit, IoError>`. Directory and
metadata helpers provide `std.fs.exists(&path)`, `std.fs.is_file(&path)`, and
`std.fs.is_dir(&path)` returning `Bool` (returning `false` for missing, empty,
or embedded-NUL paths), `std.fs.mkdir_all(&path)` returning
`Result<Unit, IoError>` (idempotent recursive directory creation; returns
`EEXIST`/`ENOTDIR` when colliding with a non-directory), and
`std.fs.list_dir(&path)` returning `Result<Array<Text>, IoError>` (entries
excluding `.` and `..`, UTF-8 validated with `EILSEQ` on malformed names, and
sorted deterministically in unsigned-byte lexicographical order). Bounded
streaming I/O uses the built-in move-only owned handle `File`:
`std.fs.open_read(&path)` and `std.fs.open_write(&path)` return
`Result<File, IoError>`; `std.fs.read_chunk(&mut f, max_bytes)` returns
`Result<Array<U8>, IoError>` (empty array at EOF);
`std.fs.write_chunk(&mut f, &bytes)` returns `Result<USize, IoError>`;
`std.fs.flush(&mut f)` and `std.fs.close(move f)` return
`Result<Unit, IoError>`. Unclosed `File` handles are flushed (if
writable) and closed deterministically on scope exit, early return, `?`
propagation, or overwrite. All `std.fs.*` calls require `io`.
`IoError.code` is host errno on this Linux target. Embedded-NUL paths return
EINVAL; invalid UTF-8 in `read_text` or `list_dir` returns EILSEQ. Writes preserve bytes but
are not atomic and can leave partial files on failure. See
[filesystem fixture](../tests/fixtures/filesystem/roundtrip.l001),
[filesystem dir/metadata fixture](../tests/fixtures/std_fs_dir/ops.l001),
[native resources fixture](../tests/fixtures/native_resources/stream_fs.l001),
[decision 0033](decisions/0033-filesystem.md),
[decision 0061](decisions/0061-native-resources-and-cpu-model-decisions.md), and
[decision 0074](decisions/0074-std-fs-dir-and-metadata.md).

Scoped hermetic I/O mocking uses the built-in move-only owned handle `IoMock`
and `std.io.*` (all requiring `io`): `std.io.mock_begin()` returns `IoMock` and
activates an isolated in-memory virtual environment (default `cwd = "/mock"`,
empty virtual files/env/argv/console); `std.io.mock_set_file(&mut io, &path, &text)`,
`std.io.mock_set_env(&mut io, &key, &val)`, `std.io.mock_set_cwd(&mut io, &dir)`,
and `std.io.mock_set_args(&mut io, &args)` configure virtual state;
`std.io.mock_stdout(&io)`, `std.io.mock_stderr(&io)`, and
`std.io.mock_get_file(&io, &path)` (`Option<Text>`) inspect captured outputs
and virtual files. While active, `std.console.*`, `std.fs.*` (with streaming
`open_read`/`open_write` returning `ENOSYS`), `std.env.*`, and `std.process.*`
operate hermetically on the active `IoMock` without touching the host OS.
Nested `IoMock` scopes stack cleanly and restore the prior scope (or real host
I/O) deterministically on drop, early return, or `?` propagation. Programs that
do not use `IoMock` emit zero mock runtime code. See
[io capabilities suite](../tests/io_capabilities.sh) and
[decision 0078](decisions/0078-swappable-io-capabilities.md).

`std.discard_result(value, "reason")` deliberately consumes an otherwise
forbidden discarded Result; the reason must be a nonempty literal, and source
should explain the decision at the call site. See
[Result fixture](../tests/fixtures/question_mark/discard.l001).

`Tensor` is a built-in move-only owned handle for 2D `F64`/`F32` tensors
with reverse-mode automatic differentiation (`TensorError` reports
`ShapeMismatch`, `DtypeMismatch`, `InvalidShape`, `InvalidOperation`,
`OutOfMemory`, `NoGradient`, `DeviceUnavailable`, `DeviceMismatch`, and
`DeviceExecutionFailed`). Operations include `std.tensor.from_f64/from_f32`,
`add`, `sub`, `mul`, `matmul`, `add_bias`, `scale`, `tanh`, `relu`, `gelu`, `transpose`, `softmax`, `layer_norm`, `embedding`,
`reshape`, `slice_cols`, `concat_cols`, `sum`, `mean`, `mse_loss`,
`softmax_ce_loss`, `backward`, `zero_grad`, `grad_norm`, `clip_grad_norm`,
`sgd_step`, `adamw_step`,
`rows`, `cols`, `is_f64`, `gpu_available`, `is_gpu`, `to_gpu`, `to_cpu`,
`to_f64/to_f32`, `grad_f64/grad_f32`,
`item_f64/item_f32`, and `argmax_row`. Leaf gradients accumulate across
`backward` calls until cleared with `zero_grad`. Calling `backward` on a
scalar leaf directly adds one to its gradient. F32 layer normalization computes
row statistics in double precision for both the forward and backward passes.
Backward on a graph that retained an operand updated by SGD or AdamW returns
`TensorError.InvalidOperation` before changing gradients. This includes AdamW
moment buffers used in a forward operation. Build a fresh graph after the
optimizer step. Gradient clipping also returns `InvalidOperation` without
modifying gradients if the pre-clip norm is nonfinite or exceeds the F64 range.
Intermediate autograd nodes are released
deterministically when owning handles drop. `l001c build/run/test` accepts opt-in
`--tensor-backend <cpu|simd|blas|cuda>` (default `cpu`, the scalar reference oracle;
`simd` selects cache-blocked in-repo SIMD kernels; `blas` dispatches to CBLAS
when installed, failing closed if absent; `cuda` loads the NVIDIA CUDA Driver
API + embedded `sm_50` PTX kernels with explicit `to_gpu`/`to_cpu` transfers,
strict `DeviceMismatch` checks, deterministic device buffer cleanup on drop,
and build-time fail-closed rejection on hosts without a CUDA driver) and records
`"tensor_backend"` in `*.build.json` and incremental cache keys. Distributed
multi-GPU execution, Vulkan, and Metal backends remain unimplemented (see
[decision 0075](decisions/0075-m07b-gpu-tensor-backend-contract.md) and
[M07b GPU suite](../tests/tensor_gpu.sh)). See
[tensor autodiff fixture](../tests/fixtures/tensor_autodiff/ops_and_grad.l001),
[M07a backend suite](../tests/tensor_m07a.sh),
[M08 transformer suite](../tests/tensor_m08.sh),
[M09 multi-head & checkpoint suite](../tests/tensor_m09.sh),
[M10 grad clipping & tokenizer suite](../tests/tensor_m10.sh),
[decision 0061](decisions/0061-native-resources-and-cpu-model-decisions.md),
[decision 0067](decisions/0067-m07-tensor-accelerator-backend-scope.md),
[decision 0068](decisions/0068-m08-transformer-tensor-primitives-and-adamw.md),
[decision 0070](decisions/0070-m09-tensor-shape-partition-and-multihead-checkpointing.md), and
[decision 0072](decisions/0072-m10-grad-clipping-and-pure-l001-tokenizer.md).

## Failures and diagnostics

Source/type/ownership/effect errors fail before native C emission. Checked
arithmetic, bounds, panic, malformed runtime UTF-8 and other language traps
exit 101 with source line; resource failures such as OOM, size/refcount
overflow, and console write failure exit 102. Traps do not guarantee cleanup.
Recoverable `Result`/`Option` paths are distinct from traps: numeric parsing,
checked conversion, UTF-8 conversion, filesystem I/O, and missing argv use
typed outcomes. `?` propagates an exact `Result<T, E>` error type in
`Result`-returning functions and propagates `None` for `Option<T>` in
`Option`-returning functions (running reverse scope and in-flight temporary
cleanup). See [decision 0021](decisions/0021-question-mark.md),
[decision 0028](decisions/0028-driver.md), and
[decision 0066](decisions/0066-option-try-and-array-extend.md).

`--diagnostics text|json` selects human positions or a versioned
[diagnostics-v1](../schemas/diagnostics-v1.json) envelope with stable codes,
severity, half-open byte spans, related data, and bounded suggestions.
Machine output stays on stdout; logs and compiler progress stay on stderr.
The five compiler/driver categories are source, configuration, toolchain,
internal, and success; command exits are 0 success, 1 source, 2 invocation or
configuration, 3 toolchain/SDK, 4 internal, and 130 cancellation. `run`
forwards program status; 124 means timeout and signal exits are 128+signal,
with cause recorded separately. See
[diagnostic examples](../tests/json_diagnostics.sh) and
[decision 0036](decisions/0036-json-diagnostics.md).

## Toolchain and agent tools

`l001.toml` supports `[project]` name/language/entry, `[build]` host target and
debug/release profile, local `[dependencies]`, and `[native]` sources,
include_dirs, libraries, external_roots. Paths are canonicalized and validated;
native values are argv data, never shell text. Manifest-driven commands import
source from directly declared local packages; each dependency may import its
own declared dependencies. Transitive reachability alone does not authorize
an import. Qualified module names remain global and collision-checked; `pub`
visibility/effects are checked across packages. Each manifest's `src/main.l001`
entry retains the module-name exception without adding a native entry point.
Dependency native inputs retain their package-relative origins and appear
once in deterministic dependent-before-dependency order. Source/native changes
invalidate caches. Source-file commands remain source-tree-only. No downloads
or build scripts. See [package example](../examples/local_packages/app),
[technical update](technical-update.md),
[manifest example](../tests/fixtures/m3_integration/project/l001.toml) and
[decision 0026](decisions/0026-manifest.md).

The C bridge accepts Bool, fixed-width integers, USize, F32/F64, Unit returns,
nonempty plain Copy records made only of non-Unit scalar fields, and scoped
scalar array buffer views (`&Array<S>` / `&mut Array<S>` for non-Unit scalar
`S`, passed as `l001_slice_const_<s>` / `l001_slice_mut_<s>` `{ data, length }`
structs without capacity so native code cannot reallocate). It rejects owned
values (`Text`, `Array<T>`, `File`), non-array borrows, array-of-owned views,
enums, callbacks, variadics, nested/empty records, and Unit parameters before
code generation. C definitions, calling conventions, and memory behavior are
trusted; wrappers must use the generated target-specific header and must not
retain scoped buffer pointers after returning. See
[decision 0034](decisions/0034-c-ffi.md),
[decision 0061](decisions/0061-native-resources-and-cpu-model-decisions.md), and
[decision 0076](decisions/0076-export-c-library-emission.md).

`export "C" fn` exports an L001 function with unmangled C17 linkage and
public visibility (`L001_API`) without requiring `main`. Exported signatures
support non-Unit scalars, `Unit` returns (`void`), nonempty plain scalar Copy
records, and read-only scoped scalar array views (`&Array<S>` ->
`l001_slice_const_<s>`); mutable borrowed arrays (`&mut Array<S>`) are rejected
so L001 resizing cannot reallocate caller-owned buffers. `l001c build PATH
--c-lib shared|static -o LIB` builds a shared or static native library with a
companion public C17/C++ header (`<LIB>.h`), and `l001c emit PATH --kind
c-lib|c-header` emits reentrant library C source (no `main`) or the standalone
header. See [C library export suite](../tests/c_lib_export.sh) and
[decision 0076](decisions/0076-export-c-library-emission.md).

| Command | Contract and example |
| --- | --- |
| `l001c init NAME` | Creates manifest and entry source without replacing paths; [driver suite](../tests/driver.sh). |
| `l001c check [PATH]` | Checks source/project without running user code; [M3 project](../tests/fixtures/m3_integration/project). |
| `l001c check [PATH] --library` | Checks the reachable library graph without requiring `main`; also supported by inspection, edits and HIR/MIR emission, not native builds; [technical update](technical-update.md). |
| `l001c build [PATH] -o FILE --cc gcc [--release] [--c-lib shared\|static]` | Emits per-module C17 units, private runtime headers, native executable or C library (`<FILE>.h`), lock/build metadata; no user-code execution. GCC is a fallback, not parity. |
| `l001c run PROJECT -- args` | Builds then executes, forwarding argv, bounding child streams and time; [driver suite](../tests/driver.sh). |
| `l001c doctor [PROJECT] --cc gcc` | Probes host compiler/SDK; default probes Clang/LLD. |
| `l001c emit PATH --kind hir\|mir\|c\|c-lib\|c-header` | Checked, inspectable intermediate, C executable/library, or public C17 header output; [inspection suite](../tests/inspect.sh). |
| `l001c fmt [PATH] [--check]` | CST/trivia-preserving formatting; check mode does not write; [formatter suite](../tests/formatter.sh). |
| `l001c inspect symbol\|callers\|layout\|cost NAME [PATH] --json` | Resolved, bounded, versioned summaries; layouts are target-labeled private ABI; [inspection schema](../schemas/inspection-v1.json). |
| `l001c edit REQUEST.json [PROJECT] --json` | Preview by default; apply validates document hash/symbol, rechecks dependents, atomically replaces the target declaration; [edit schemas](../schemas/edit-request-v1.json). |
| `l001c capabilities --json` | Built-in support registry; [schema](../schemas/capabilities-report-v1.json). |
| `l001c test [PATH] [--cc gcc] [--release] [--filter SUBSTR] [--incremental] [--json]` | Compiles and runs `test "name" [!{effects}] { ... }` blocks in isolated subprocesses with `std.assert(Bool, &Text)` and per-module transitive incremental caching; [native test suite](../tests/native_test_runner.sh) and [decision 0077](decisions/0077-native-test-blocks-and-incremental-runner.md). |
| `l001c verify`, `eval` | Reserved, unsupported, nonzero; no placeholder proof result. |

`check/build PROJECT --incremental` keys caches on source/interface/body graph,
compiler/runtime versions, target, flags, native inputs, and output path. A
private body change invalidates its module; a public interface change also
invalidates importers. Cache misses currently recheck the reachable graph
conservatively. No proof result is reused. `--dump-invalidation` returns
[invalidation-v1](../schemas/invalidation-v1.json). Build metadata lists
versions, hashes, flags, artifacts, and FFI trust assumptions; generated C
remains inspectable after backend failure. The backend uses fixed-width C17
types and checks target-specific layout, but does not promise a stable public
ABI or independent L001 linker. See [decisions 0027](decisions/0027-module-backend.md),
[0028](decisions/0028-driver.md), and [0042](decisions/0042-invalidation.md).

Function/type metadata has stable declaration identity under body-only edits,
source origins, interface/body hashes, ownership/effects, local cost/trap sites,
and separate check/test/proof slots. `inspect cost` reports source intent and
lowered sites, not measured allocation, universal time/space bounds, or
transitive cost when unresolved. See
[symbol schema](../schemas/symbol-metadata-v1.json),
[decision 0038](decisions/0038-symbol-metadata.md), and
[decision 0040](decisions/0040-cost-sites.md).

`check --dump-metadata --metadata-version 2` adds checked scalar constants in a
separate array; version 1 remains the default. Each constant has `constant`
containing its scalar `type` and a folded value string (or null for internal
unchecked metadata). Integers are exact decimal strings, Bool is `true`/`false`,
Unit is `unit`, and finite floats use round-trip decimal strings preserving
negative zero. The signature excludes the initializer; `body_hash` hashes its
tokens and the v2 interface hash also binds the folded value. Public constants
depending on private inputs therefore update the v2 module interface view.
This view is separate from legacy cache/interface hash domains.

`inspect symbol module.CONST PATH --metadata-version 2 --body` exposes only the
initializer expression, with existing byte/item limits and explicit truncation.
Constants are not functions or layouts; callers/cost/layout queries on them
reject. Edit-v1 requests may replace one same-name scalar constant and recheck
the selected reachable graph before preview/apply. Default schemas and proof
statuses are unchanged. See [technical update](technical-update.md),
[metadata v2](../schemas/symbol-metadata-v2.json),
[inspection v2](../schemas/inspection-v2.json), and the
[example](../examples/constant_tools).

## Complexity and cost

Complexity below is for the named operation on current data sizes; it is not
a whole-program bound. `n` is element/byte count, and `a+b` is combined Text
length. Allocation and OOM behavior remain observable and separately reported.

| Operation | Time | Additional storage |
| --- | --- | --- |
| `std.text.byte_len`, `std.text.clone`, `std.text.byte_at` | O(1) | O(1) handle; clone retains backing |
| `std.text.equals`, `std.text.find_byte` | O(1) identity/length shortcut for equals, else O(n) | O(1) |
| `std.text.concat` | O(a+b) | O(a+b) new bytes |
| `std.text.from_utf8`, `std.text.slice_utf8` | O(n) validate and copy | O(n) on success |
| `std.text.to_bytes` | O(n) byte copy | O(n) independent `Array<U8>` |
| `std.array.len/capacity/pop` | O(1) | O(1) |
| `std.array.push` | Amortized O(1), worst O(n) | Up to O(n) growth |
| `std.array.reserve` | O(1) without growth, else O(n) | Up to O(n) growth |
| `std.array.clone` | O(n) | O(n) independent backing |
| `std.array.sort` on I64/U64 | O(n log n) worst case | O(1) auxiliary elements |
| `std.num.parse_SUFFIX`, `format_SUFFIX` | O(n) digits/bytes | Formatting allocates O(n) Text |

Repeated Text concatenation can be quadratic; array capacity is not an exact
API promise. FFI, filesystem, console, OS scheduling, and unresolved callees
have unknown transitive cost. Static `inspect cost` facts are neither runtime
measurements nor formal complexity proofs; [decision 0040](decisions/0040-cost-sites.md)
records the distinction.

## Verification extension and limits

The parser reserves `requires`, `ensures`, `invariant`, `old`, `result`, `test`,
`property`, `comptime`, and `verify` with explicit nonzero unsupported syntax
diagnostics. There is no solver, contract checker, general compile-time
evaluator, generated-property runner, or proof-producing `verify` command.
Metadata slots are *future storage*: check `passed` means the checker and MIR
verifier succeeded, test is `not_run` until external evidence is attached, and
proof is `not_requested`/unproven. Tests never promote proof status. The
approved [design extension](../RFS_AI_Language_Codex_Astra_Design_v0_1.md)
describes possible future obligations and `unknown`/timeout outcomes; none is
claimed here. See [decision 0044](decisions/0044-reference-scope.md).

Unsupported or deferred: owned-element/nested arrays, float/stable sort,
network packages, general compile-time execution, contracts,
formal verification, unverified Windows configurations, broad FFI (owned values, borrows, callbacks,
variadics), arbitrary pointer values, escaping/stored borrows, implicit numeric
conversion, match guards/nested payload patterns, block comments, and a public
stable ABI. Historical GCC M2 sanitizer, Linux Clang/LLD parity and bounded native
Windows evidence covers its recorded snapshots, not this changed compiler.
See [current limitations](limitations.md); current-candidate sanitizer/parity,
other-platform layout and full M5 baseline evaluation require separate gates.
