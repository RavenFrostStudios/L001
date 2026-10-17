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
| `match value { pattern => { ... }, ... }` | Subject runs once. Bool arms must be exhaustive; integer matches need `_`; duplicate/unreachable arms reject. | [match suite](../tests/match_const.sh) |
| `const LIMIT: I32 = 4 + 2;` | Top-level typed scalar folding allows scalar operators and const references, not calls or general evaluation. | [match/const suite](../tests/match_const.sh) |
| `record Pair { left: I32, right: I32 }`, `Pair { right: 2, left: 1 }`, `p.left` | Nominal identity; all fields exactly once; constructor expressions run in written order. Inline recursion rejects. | [record fixture](../tests/fixtures/records/smoke.l001) |
| `enum Choice { One(I32), Empty }`, `Choice.One(4)` | Qualified constructors, positional payloads, nominal types, exhaustive variant matches; inactive payloads are never read. | [enum fixture](../tests/fixtures/enums/smoke.l001) |
| `Option<T>`, `Result<T,E>`, `Some(x)`, `None`, `Ok(x)`, `Err(e)` | Constructors need an expected type; unannotated ambiguous forms reject. Payload Copy status is derived transitively. | [sum fixture](../tests/fixtures/option_result/result.l001) |
| `match move owned { ... }`, `result?` | Consuming match transfers selected owned payload and drops unused payloads; `?` propagates exactly matching error `E` with cleanup. | [Result fixture](../tests/fixtures/question_mark/propagate.l001) |
| `Array<T>`, `[1, 2]`, `[]`, `a[i]`, `a[i] = value` | `T` must be Copy; empty literal needs context; `i` is USize and checked in both profiles. | [array fixture](../tests/fixtures/array_runtime/smoke.l001) |
| `extern "C" fn twice(x: I32) -> I32 !{ffi};` | Exact C symbol and restricted ABI; native definition remains trusted. | [FFI project](../tests/fixtures/c_ffi/project) |

Expressions include literals, names, calls, grouping, field/index access, record
and array construction, unary `! - ~ move & &mut`, binary arithmetic/bitwise/
comparison/Bool operators, if-expressions, and postfix `?`. The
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
| Integer `+ - *`, unary `-`, `/ %` | Every width checks overflow/underflow and zero division; signed min divided/remaindered by -1 traps. Quotient truncates toward zero; remainder has dividend sign. | [numeric edges](../tests/integer.sh) |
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
bytes. No character/grapheme indexing API is implied. See
[Text fixture](../tests/fixtures/std_text/unicode_nul.l001) and
[decision 0031](decisions/0031-std-text.md).

`Array<T>` uses contiguous storage for Copy T. `std.array.len/capacity(&a)`
are O(1); `push(&mut a, value)` is amortized O(1), worst O(n) growth;
`pop(&mut a)` is O(1) and returns `Option<T>`; `reserve(&mut a, additional)`
guarantees room for `len + additional`, O(1) without growth or O(n) with it;
`clone(&a)` is O(n) time/storage and independent. `sort(&mut a)` is ascending,
deterministic, unstable heapsort only for I64/U64, O(n log n) worst-case time
and O(1) auxiliary element storage. Capacity growth is geometric but exact
capacity is not promised. See [array fixture](../tests/fixtures/std_array/growth.l001)
and [decision 0030](decisions/0030-std-array.md).

`std.console.print_i64(I64)`, `print_usize(USize)`, and `print_text(&Text)`
return Unit and write stdout. `std.console.eprint_i64(I64)`,
`eprint_usize(USize)`, and `eprint_text(&Text)` return Unit and write stderr.
Each writes one trailing LF and flushes its stream; Text bytes,
including NUL, are preserved. `std.process.arg_count()` excludes argv[0];
`arg(USize)` returns a zero-based `Option<Text>` copy or `None`. All require
`io`. See [console/process fixture](../tests/fixtures/console_process/streams.l001)
and [decision 0032](decisions/0032-console-process.md).

`std.fs.read_bytes/read_text(&path)` return `Result<Array<U8>, IoError>` and
`Result<Text, IoError>`; `write_bytes(&path,&bytes)` and
`write_text(&path,&text)` return `Result<Unit, IoError>`. All require `io`.
`IoError.code` is host errno on this Linux target. Embedded-NUL paths return
EINVAL; invalid UTF-8 in `read_text` returns EILSEQ. Writes preserve bytes but
are not atomic and can leave partial files on failure. See
[filesystem fixture](../tests/fixtures/filesystem/roundtrip.l001) and
[decision 0033](decisions/0033-filesystem.md).

`std.discard_result(value, "reason")` deliberately consumes an otherwise
forbidden discarded Result; the reason must be a nonempty literal, and source
should explain the decision at the call site. See
[Result fixture](../tests/fixtures/question_mark/discard.l001).

## Failures and diagnostics

Source/type/ownership/effect errors fail before native C emission. Checked
arithmetic, bounds, panic, malformed runtime UTF-8 and other language traps
exit 101 with source line; resource failures such as OOM, size/refcount
overflow, and console write failure exit 102. Traps do not guarantee cleanup.
Recoverable `Result`/`Option` paths are distinct from traps: numeric parsing,
checked conversion, UTF-8 conversion, filesystem I/O, and missing argv use
typed outcomes. `?` propagates only an exact error type. See
[decision 0021](decisions/0021-question-mark.md) and
[decision 0028](decisions/0028-driver.md).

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
native values are argv data, never shell text. Dependencies are recursively
hashed for lock data and manifest-driven commands can link their source with
direct-dependency visibility and fully qualified collision-checked names.
No aliases, network resolution or build scripts are enabled. Source-file
commands retain source-tree-only resolution. See
[manifest example](../tests/fixtures/m3_integration/project/l001.toml) and
[the technical update](technical-update.md) for the current package rules;
[decision 0026](decisions/0026-manifest.md) records the original manifest slice.

The C bridge accepts Bool, fixed-width integers, USize, F32/F64, Unit returns,
and nonempty plain Copy records made only of non-Unit scalar fields. It rejects
owned values, borrows, enums, callbacks, variadics, nested/empty records, and
Unit parameters before code generation. C definitions, calling conventions,
and memory behavior are trusted; wrappers must use the generated target-specific
header. See [decision 0034](decisions/0034-c-ffi.md).

| Command | Contract and example |
| --- | --- |
| `l001c init NAME` | Creates manifest and entry source without replacing paths; [driver suite](../tests/driver.sh). |
| `l001c check [PATH]` | Checks source/project without running user code; [M3 project](../tests/fixtures/m3_integration/project). |
| `l001c build [PATH] -o FILE --cc gcc [--release]` | Emits per-module C17 units, private runtime headers, native executable, lock/build metadata; no user-code execution. GCC is a fallback, not parity. |
| `l001c run PROJECT -- args` | Builds then executes, forwarding argv, bounding child streams and time; [driver suite](../tests/driver.sh). |
| `l001c doctor [PROJECT] --cc gcc` | Probes host compiler/SDK; default probes Clang/LLD. |
| `l001c emit PATH --kind hir\|mir\|c` | Checked, inspectable intermediate or C output; [inspection suite](../tests/inspect.sh). |
| `l001c fmt [PATH] [--check]` | CST/trivia-preserving formatting; check mode does not write; [formatter suite](../tests/formatter.sh). |
| `l001c inspect symbol\|callers\|layout\|cost NAME [PATH] --json` | Resolved, bounded, versioned summaries; layouts are target-labeled private ABI; [inspection schema](../schemas/inspection-v1.json). |
| `l001c edit REQUEST.json [PROJECT] --json` | Preview by default; apply validates document hash/symbol, rechecks dependents, atomically replaces the target declaration; [edit schemas](../schemas/edit-request-v1.json). |
| `l001c capabilities --json` | Built-in support registry; [schema](../schemas/capabilities-report-v1.json). |
| `l001c test`, `verify`, `eval` | Reserved, unsupported, nonzero; no placeholder proof or test result. |

Explicit `--library` supports check/inspection/edits and HIR/MIR emission without
`main`, over the reachable import graph only. It does not enable native library
generation or C emission. Metadata/inspection defaults remain version 1;
`--metadata-version 2` exposes checked scalar constants and their initializer
hashes/values. Existing declaration edits can replace constants with the same
stale-document and recheck protections. See [technical examples](technical-update.md).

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

## Complexity and cost

Complexity below is for the named operation on current data sizes; it is not
a whole-program bound. `n` is element/byte count, and `a+b` is combined Text
length. Allocation and OOM behavior remain observable and separately reported.

| Operation | Time | Additional storage |
| --- | --- | --- |
| `std.text.byte_len`, `std.text.clone` | O(1) | O(1) handle; clone retains backing |
| `std.text.equals` | O(1) identity/length shortcut, else O(n) | O(1) |
| `std.text.concat` | O(a+b) | O(a+b) new bytes |
| `std.text.from_utf8` | O(n) validate and copy | O(n) on success |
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
package aliases/re-exports, native static/shared library generation, general compile-time execution, contracts,
formal verification, Windows, broad FFI (owned values, borrows, callbacks,
variadics), arbitrary pointer values, escaping/stored borrows, implicit numeric
conversion, match guards/nested payload patterns, block comments, and a public
stable ABI. Historical local GCC M2 generated-program sanitizer results are
source-snapshot-specific. Sanitizers, Clang/LLD parity, benchmark evidence,
other-platform layout and full M5 baseline evaluation require separate evidence
for the sources, tools and target being claimed.
