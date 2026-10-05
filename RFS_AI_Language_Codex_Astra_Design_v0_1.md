# L001 Baseline Technical Specification Excerpt

Created by RavenFrostStudios. Copyright (c) 2026 RavenFrostStudios.

This is a publication excerpt of the revision 0.1 baseline specification.
Original section numbers and normative code examples are retained for
conformance checks. Private execution directives, product/research briefs,
symbolic experiments, and delivery plans are intentionally not included.
The legacy filename is retained for test and documentation compatibility.
The specification describes intended behavior, not verified implementation
or performance. Consult docs/reference.md and docs/limitations.md for the
implemented subset. No license or complete-baseline claim is implied.

## 3. Product scope and boundaries

### 3.1 Required baseline, delivered incrementally

- UTF-8 source files with an ASCII-based canonical grammar.
- Static typing, explicit function interfaces, and local type inference.
- Fixed-width integers, booleans, floating point, immutable UTF-8 text, records, and nonrecursive tagged enums.
- `Option<T>`, `Result<T,E>`, and packed `Array<T>` as compiler-supported generic families.
- Functions, conditionals, loops, exhaustive matching, lexical scope, and explicit returns.
- Predictable evaluation order and checked operations.
- Explicit moves for owned values and restricted nonescaping borrows.
- Modules with explicit qualified imports and acyclic dependencies.
- A minimal standard library for arrays, text, numeric conversion, process arguments, and file/console I/O.
- C output from typed IR; native compilation and linking through pinned toolchain versions.
- Text and versioned JSON diagnostics, canonical formatting, inspection commands, and validated symbol replacement.
- Ordinary compiler/runtime tests, conformance examples, performance measurements, and an AI benchmark harness.
- A documented future contract/verification boundary, without pretending that verification exists.

### 3.2 Deliberately deferred

- A custom linker, assembler, register allocator, or optimizing native backend.
- A direct LLVM backend until the baseline semantics and tests are stable enough to justify it.
- A newly trained tokenizer or model; neither is required to use the language.
- A custom glyph alphabet as the canonical storage format.
- User-defined generics, traits, operator overloading, inheritance, macros, reflection, and dynamic evaluation.
- General references, stored borrows, closures, async, threads, shared mutable objects, and a full borrow checker.
- Arbitrary user-defined destructors and a tracing garbage collector.
- General raw-pointer manipulation in ordinary source.
- Full C++ ABI interoperability, Unreal reflection integration, and automatic wrapping of arbitrary libraries.
- Package hosting, a package registry, self-hosting, and a complete IDE.
- Implicit parallelization and automatic algorithm substitution.
- Full formal verification, attached test syntax, property generation, and general compile-time execution.

General-purpose describes the core computational model and expansion direction. The baseline does not claim feature or ecosystem parity with C++, C#, or Python.

## 4. Core architecture decisions

| Decision | Baseline choice | Rationale / expansion path |
| --- | --- | --- |
| Compiler implementation | C++20, CMake, ordinary native tests | Supports native implementation and later LLVM integration |
| First code-generation target | Portable C17 plus a small runtime | Reuse Clang optimization and LLD rather than build a backend |
| Initial native targets | x86-64; Windows first for delivery, Linux for supported development/testing | Keep target assumptions explicit |
| Source form | ASCII keywords/operators; braces; mandatory statement semicolons | Familiar, deterministic boundaries for generation and edits |
| Type model | Static, nominal records/enums; local inference | Stable interfaces with less repeated annotation |
| Ownership | Copy scalars/eligible records; explicit moves for owned aggregates; limited call-scoped borrows | Avoid invisible deep copies and general lifetime machinery |
| Text | Immutable reference-counted UTF-8 storage; explicit clone | Safe sharing with visible ownership operations |
| Arrays | Unique ownership, contiguous elements, explicit clone | Compact data and visible duplication |
| External effects | Explicit `!{io}` and `!{ffi}` declarations | Support local reasoning and later analysis |
| Errors | Typed `Result`; traps for violated language/runtime invariants | Keep recoverable failures explicit |
| Future proof boundary | Typed high-level IR, specification metadata, versioned obligations | Attach verification before low-level details obscure intent |
| Canonical tools | CLI first, optional protocol adapter later | Works with agent shells and human workflows |

C++20 is the compiler's implementation language; C17 is its initial generated output. These are not competing backend choices. Do not expose generated C types or implementation details as the public language semantics.

### 4.1 Compiler pipeline

```mermaid
flowchart TD
    A["Source and manifest"] --> B["Lexer and parser"]
    B --> C["Names and typed HIR"]
    C --> D["Effects and ownership checks"]
    D --> E["Control-flow MIR"]
    E --> F["C17 emission"]
    F --> G["Clang and LLD"]
    G --> H["Native executable"]
    C -.-> I["Future contract verifier"]
    E -.-> J["Future LLVM backend"]
```

Keep high-level constructs long enough to explain costs and attach contracts. Do not make generated C the only reusable representation of the program.

## 5. Lexical and formatting specification

### 5.1 Source and identifiers

- Source encoding is valid UTF-8. Reject invalid sequences with an exact byte span.
- Identifiers use `[A-Za-z_][A-Za-z0-9_]*` in the baseline. Unicode is allowed inside text literals and comments.
- Identifiers are case-sensitive. Public documentation should use `PascalCase` for types and `snake_case` for values/functions.
- Newlines are whitespace, not block syntax. Normalize line endings in the formatter without changing text literal values.
- Line comments begin with `//`; documentation comments begin with `///`. Block comments are deferred.
- Text literals use double quotes with `\n`, `\r`, `\t`, `\0`, `\\`, `\"`, and `\u{HEX}` escapes. Unicode escapes must encode valid scalar values.
- Embedded NUL is legal in `Text`, because its length is explicit. APIs requiring OS path strings must reject embedded NUL rather than truncate.
- No string interpolation or multiline literal syntax in the baseline.
- Decimal integer literals may contain separating underscores; define and test placement restrictions. Hexadecimal `0x` literals are supported. Binary literals can follow later.
- Decimal floating literals require a fractional part or exponent. Unsuffixed integers default to `I64`, floats to `F64`, unless an expected numeric type is available.
- Literal conversion to the expected type must be range-checked. `-9223372036854775808` must work as an `I64` literal despite unary-minus parsing.

### 5.2 Boundaries and formatting

- Braces delimit blocks and record fields.
- Semicolons terminate imports, bindings, assignments, returns, `break`, `continue`, and expression statements.
- No automatic semicolon insertion.
- Commas delimit parameters, arguments, record fields, enum fields, and match arms; trailing commas are legal.
- The formatter has one default style and must be idempotent.
- Formatting must preserve comments and semantic token identity. Do not build it by discarding comments and printing an AST alone.
- A small change should not reformat unrelated declarations.
- Parentheses clarify grouping; comparison chaining such as `a < b < c` is rejected.

The default grammar intentionally uses words and familiar symbols. A later symbolic frontend must lower to the same HIR and obey the same semantics. It must not become a second independently evolving language.

## 6. Baseline syntax

### 6.1 Complete scalar example

```l001
module app;
import std.console;

fn clamp(x: I64, low: I64, high: I64) -> I64 {
    if low > high {
        panic("invalid bounds");
    }
    if x < low { return low; }
    if x > high { return high; }
    return x;
}

fn main() -> I32 !{io} {
    let clamped = clamp(125, 0, 100);
    std.console.print_i64(clamped);
    return 0;
}
```

`panic` is a compiler intrinsic that reports a trap and terminates. Printing uses an explicit I/O effect. A pure function may trap; purity is not a claim of totality.

### 6.2 Records and updates

```l001
record Player {
    health: I64,
    armor: I64,
}

fn damage(player: Player, amount: I64) -> Player {
    if amount < 0 { panic("negative damage"); }
    let next = if amount >= player.health { 0 } else { player.health - amount };
    return Player { health: next, armor: player.armor };
}
```

This record is `Copy` because all its fields are `Copy`. This example assumes valid nonnegative incoming health; future contracts can express that invariant. The compiler must not invent a health invariant from field names.

Record update sugar such as `player with {...}` is deferred until copy/move behavior is unambiguous. Baseline constructors name every field exactly once; omitted fields, duplicate fields, and unknown fields are errors. Field defaults are deferred.

### 6.3 Arrays and explicit mutation

```l001
module app;
import std.array;

fn total(values: &Array<I64>) -> I64 {
    var sum: I64 = 0;
    for i in 0 .. std.array.len(values) {
        sum = sum + values[i];
    }
    return sum;
}

fn main() -> I32 {
    var values: Array<I64> = [9, 2, 7, 1];
    std.array.sort(&mut values);
    let answer = total(&values);
    if answer != 19 { return 1; }
    return 0;
}
```

`0 .. length` is a half-open range. Here the zero literal is inferred as `USize`. The iteration range is evaluated once. Arithmetic remains checked in release builds.

### 6.4 Recoverable errors

```l001
module app;
import std.fs;
import std.console;
import std.text;

fn main() -> I32 !{io} {
    let path = "input.txt";
    let outcome = std.fs.read_text(&path);
    match move outcome {
        Ok(content) => {
            std.console.print_usize(std.text.byte_len(&content));
            return 0;
        },
        Err(error) => {
            std.console.print_i64(error.code);
            return 1;
        },
    }
}
```

The `Result<Text, IoError>` is consumed by the match. The selected payload receives ownership. `IoError` is a small `Copy` record in the baseline. All examples must eventually become compiler acceptance fixtures; until then they are normative design examples, not executed evidence.

### 6.5 Tagged enums and constants

```l001
enum SearchOutcome {
    Found(USize),
    Missing,
}

const default_limit: I64 = 100;

fn found_index(outcome: SearchOutcome) -> Option<USize> {
    match outcome {
        SearchOutcome.Found(index) => { return Some(index); },
        SearchOutcome.Missing => { return None; },
    }
}
```

User variants are qualified by their nominal enum type; the built-in `Some`, `None`, `Ok`, and `Err` forms are reserved constructors resolved by expected type. Variant payloads are positional and may contain multiple fields. Zero-payload variants omit parentheses. Non-Copy variants require a consuming `match move value` when payload ownership is extracted; nonconsuming borrowed pattern extraction for owned payloads is deferred. Matching Copy values does not move them.

Constants require an explicit type and a scalar literal/operator expression without function calls. This restricted folding is part of ordinary compilation, not the deferred general compile-time evaluator. Out-of-range or trapping constant expressions are compile errors.

## 7. Types and representation

### 7.1 Built-in types

| Type | Semantics |
| --- | --- |
| `Unit` | No meaningful value; written `()` |
| `Bool` | Exactly `true` or `false`; no numeric truthiness |
| `I8/I16/I32/I64` | Signed fixed-width integers |
| `U8/U16/U32/U64` | Unsigned fixed-width integers |
| `USize` | Unsigned pointer-width size/index integer; 64-bit on baseline targets |
| `F32/F64` | IEEE-754 binary floating-point behavior subject to the restrictions below |
| `Text` | Immutable, valid UTF-8; length-aware owned handle |
| `Array<T>` | Unique-owned contiguous growable array; baseline `T` must be `Copy` |
| `Option<T>` | `Some(T)` or `None` |
| `Result<T,E>` | `Ok(T)` or `Err(E)` |

Baseline array element restrictions deliberately postpone destruction of non-Copy elements. Therefore `Array<Text>` is not initially supported. Process arguments are accessed by count and index rather than an `Array<Text>` return. Extending arrays to non-Copy elements requires a later ownership/lowering gate.

`Option` and `Result` may contain supported owned payloads. They are `Copy` only when all payload types are `Copy`. Nonrecursive user tagged enums follow the same rule.

### 7.2 Nominal types and layout

- Records and user enums are nominal, not structurally interchangeable.
- Inline recursive records/enums are rejected; indirection for recursive user structures is deferred.
- Field access follows declaration names. Default equality is available only for defined built-in types and explicitly supported aggregate cases; do not synthesize arbitrary ordering.
- Ordinary record ABI is private to a compiler version. Emit layout information in inspection output, but do not promise stable external binary layout.
- C interoperability uses an explicit restricted FFI representation, described later.
- For a public record, all fields are readable by importers; constructing or mutating one still follows type/ownership rules. Field-level access control is deferred. Private record types cannot leak through public signatures.
- Do not box primitive array elements or allocate one heap object per element.
- Do not claim a fixed whole-process memory footprint from payload size. Report capacity, headers, runtime, and temporary memory separately.

### 7.3 Inference and conversion

- Every function parameter and return type is written explicitly.
- Local bindings can infer their type from an initializer.
- No implicit integer widening/narrowing or float/integer conversion between already typed expressions.
- Arithmetic operands must have compatible explicit types; literal expected-type inference is allowed.
- Use `std.num.to_i32(value)`-style checked conversion functions returning `Result<..., NumericError>` for baseline conversion paths.
- Empty array literals require a known element type from context.
- Generic variants are resolved from expected type; otherwise emit a request for an annotation.
- No overload resolution except compiler-defined numeric operators and named intrinsic families. Public function names are unique within their module.

## 8. Evaluation, control flow, and numeric semantics

### 8.1 Evaluation order

Expressions evaluate left to right. Function arguments evaluate left to right exactly once. `&&` and `||` short-circuit. A conditional expression evaluates one selected branch. Record fields evaluate in source order, not declaration order.

The C emitter must introduce temporaries to preserve these rules; C argument evaluation order is not sufficient. Do not use C's unspecified behavior as language semantics.

### 8.2 Bindings and scope

- `let` creates an immutable binding; `var` creates a mutable binding.
- All locals require initializers. Definite assignment is not delegated to generated C warnings.
- Assignment requires a mutable target and exact type compatibility.
- Shadowing a visible local or parameter is rejected in the baseline. Different disjoint scopes may reuse a name.
- Global mutable variables are unsupported. Top-level scalar constants are allowed after constant evaluation of a restricted expression subset.
- Statements after an unconditional return/trap are diagnosed; the formatter must not silently delete them.

### 8.3 Control flow

- Statements: `if/else`, `while`, `for name in start .. end`, `match`, `return`, `break`, `continue`.
- `if` expressions are allowed only with both branches producing the same supported type. Baseline expression branches are single expressions.
- Match statements must be exhaustive for enums and booleans. Integer matches require a wildcard arm. Duplicate/unreachable arms are diagnosed.
- Match patterns initially support variants, payload bindings, scalar literals, and `_`. Guards and nested destructuring are deferred.
- `break` and `continue` target the nearest loop; labels are deferred.
- Non-Unit functions must return on every reachable path; a definitely diverging path need not return.
- Recursion is allowed for functions. Stack exhaustion is a resource failure, not a statically prevented condition.

### 8.4 Integer rules

- Addition, subtraction, multiplication, negation, and division detect overflow and trap in every optimization mode.
- Division by zero traps. Signed minimum divided by `-1` traps. Signed division truncates toward zero and remainder follows the dividend's sign.
- Unsigned subtraction underflow traps; it does not wrap by default.
- Explicit wrapping operations are named library intrinsics and use modulo 2^width arithmetic.
- Bitwise operators are allowed on unsigned integers. Shift counts outside `[0, width)` trap. Signed shifts are deferred.
- Use sufficiently wide or compiler-provided checked helpers without invoking signed C undefined behavior. A post-overflow check after undefined signed arithmetic is not valid.

### 8.5 Floating-point rules

- No fast-math by default and no implicit reassociation or fused multiply-add contraction.
- NaN comparisons follow IEEE rules; `NaN != NaN` is true.
- Floating division by zero follows supported IEEE behavior rather than integer trap rules.
- Baseline deterministic claims exclude cross-platform transcendental-library results and NaN payload bit patterns.
- Float-to-integer conversion is checked, including NaN, infinity, and out-of-range values.
- Future fast-math must be explicit in source/build metadata and treated as a semantic mode change.

### 8.6 Bounds and failures

Indexing performs bounds checks in all modes. Optimizations may remove a check only if they preserve behavior for every relevant input. Traps produce a stable error code and original source location where possible, then terminate nonzero. They are not catchable baseline exceptions.

Out-of-memory and reference-count overflow terminate through defined runtime failure paths. Recoverable allocation failure can be a later API feature. A trap is not guaranteed to flush all buffers or run cleanup; normal returns and error returns are.

## 9. Ownership, borrowing, and memory

This is intentionally smaller than Rust's ownership system. It must still be coherent and enforced before code generation.

### 9.1 Copy and owned values

- Scalars are `Copy`.
- Records/enums composed entirely of `Copy` values are `Copy`.
- `Text` and `Array<T>` are owned, non-Copy values. A record containing them is non-Copy.
- Assigning or passing a non-Copy local by value requires `move name` or `move place`, subject to the restrictions below.
- A fresh constructor or function result transfers ownership into its destination without an extra `move` keyword.
- Using a moved value is a compile error. Moved-from storage is not a language-visible empty value.
- `clone` is an explicit library operation. It must report its defined complexity and allocation behavior.
- No partial moves from user records in the baseline. Move the whole record or borrow its fields. Consuming enum match is a supported whole-value decomposition.

```l001
let first = "Raven";
let second = move first;       // ownership transfer; first is unavailable
let third = std.text.clone(&second); // shared immutable storage, explicit retain
```

`Text` clone normally increments a reference count and is O(1); it does not deep-copy the bytes. It remains explicit to make ownership and lifetime changes visible. Text literals can use immortal backing storage. Arrays clone their payload and are O(n).

### 9.2 Restricted borrows

- `&T` and `&mut T` are supported only as function parameters and temporary call arguments in the baseline.
- Borrowed references cannot be stored in records, arrays, locals, globals, or returned from functions.
- A shared borrow permits reading; a mutable borrow permits modifying the referent.
- An existing borrowed parameter can be forwarded to another compatible parameter. Forwarding a mutable borrow is a scoped reborrow, not an ownership transfer.
- Borrowing a temporary expression for a shared parameter is legal through the end of that full call expression. Mutable borrowing requires an initialized mutable place.
- No consuming an owned value through a shared or mutable borrow.
- Field selection and indexing implicitly dereference a borrowed parameter for access; this does not copy or move the referent. Mutation through those operations is legal only for a mutable borrow. No general `*pointer` expression is exposed initially.
- For conservative alias checking, overlapping roots conflict whenever either borrow is mutable. `f(&mut x.a, &mut x.b)` is rejected initially even if fields are disjoint.
- Validate the entire call, including nested argument evaluation: an early borrowed argument cannot be invalidated by a later argument that mutates, moves, or reallocates the same root.
- After a call completes, its temporary borrows end. No borrow escapes through FFI under safe wrapper contracts.

These restrictions make baseline borrowing useful without introducing a general lifetime language. A later extension may relax conservative cases with sound analysis; do not silently accept unsupported alias patterns.

### 9.3 Mutation and destruction

- Local mutation requires `var`; mutation of a parameter's referent requires `&mut`.
- Replacing an owned value drops the old value exactly once and moves in the new value. Evaluate the right-hand side before destroying the destination if it reads that destination.
- Scope exit drops live owned locals in reverse initialization order.
- Return, `break`, `continue`, and `?` error propagation run the relevant drops.
- Match drops any live owned values not transferred to the selected arm.
- Track conditional initialization/moves across control-flow joins. Emit drop flags where necessary.
- Loop analysis must reject use-after-move in subsequent iterations. Reinitialization before the next use may restore validity.
- Runtime text is immutable and cannot form user reference cycles. Baseline owned aggregates cannot contain recursive heap object graphs.
- No tracing garbage collector is needed for this baseline. Do not market this as free memory management: reference counts, destructors, checks, and allocations still have costs.

### 9.4 Future memory expansion

Extend in separate tested steps: arrays of owned elements, safe map containers, explicit arenas, nonescaping local slices, and eventually richer borrowing/recursive structures. Each step requires updating ownership rules, IR, FFI restrictions, and destruction tests. Preserve explicit `clone` and visible allocation decisions.

## 10. Functions, effects, and errors

### 10.1 Effects

`fn f(...) -> T !{io, ffi}` declares externally observable effect categories. An omitted effect set is empty.

- `io` covers filesystem, console, environment, process argument access, and other baseline OS interactions.
- `ffi` marks externally implemented calls whose declared contract is trusted rather than established by the compiler.
- Calls propagate required effects. A caller must declare every transitive external effect it uses; recursive groups require a fixed-point computation.
- Local allocation and controlled mutation are tracked in analysis summaries rather than required external-effect annotations. Mutation through `&mut` is visible in the interface.
- Empty effects means no declared external interaction; it does not imply termination, no allocation, no traps, constant time, or a formal proof.
- An FFI declaration may lie; inspection must mark it as a trust boundary. Safe wrappers do not make arbitrary native code memory-safe.

Later versions may refine I/O into filesystem, network, clock, and random capabilities. Keep effect identities extensible internally and schema-versioned externally. A source effect declaration is not an OS sandbox or permission grant.

### 10.2 Error handling

- Recoverable failures use `Result<T,E>` and exhaustive matching.
- The `?` suffix is supported on a `Result<T,E>` expression inside a function returning `Result<U,E>` with the exact same error type.
- `?` unwraps `Ok`; on `Err`, it drops required locals and returns the error. No implicit error conversion.
- Discarding a `Result` expression is an error unless passed to an explicitly named discard operation with a reason comment in project code. Prefer handling or propagation.
- No exception stack unwinding in the language baseline.
- C++ exceptions thrown within the compiler are implementation details and must not leak as unexplained crashes for invalid user source.

## 11. Modules and source organization

- Each file declares `module a.b;` and maps to `src/a/b.l001`, with a documented exception for `src/main.l001` and its declared entry module.
- `import std.array;` and `import app.math;` bring modules into the dependency graph; uses remain qualified.
- No wildcard imports, aliases, re-export chains, or cyclic module imports in the baseline.
- Definitions are private by default. `pub` marks exported types and functions.
- References inside a module may use local definition names. Definitions may call later definitions; name collection precedes body checking.
- Package/module initialization code is absent. No hidden import side effects.
- File discovery is deterministic; never depend on filesystem enumeration order.
- Case-insensitive filename collisions must be rejected for cross-platform portability.
- Public interface summaries include types, effects, ownership modes, and eventually contracts. Hash these independently from private body hashes.

## 12. Standard library baseline

The standard library is a practical part of the language. Keep its public surface small and explicit. Compiler-supported generics do not imply support for arbitrary user generic declarations.

| Module | Required operations / semantics |
| --- | --- |
| `std.array` | `len`, `capacity`, `push`, `pop -> Option<T>`, `reserve`, `clone`, `sort` for specified numeric types |
| `std.text` | `byte_len`, `clone`, equality, concatenation, checked UTF-8 conversion; no ambiguous character indexing |
| `std.num` | Checked integer parsing/conversion, formatting numbers to `Text`, named wrapping integer operations |
| `std.console` | `print_i64`, `print_usize`, `print_text`, error-stream output; documented newline behavior |
| `std.fs` | `read_bytes -> Result<Array<U8>,IoError>`, `read_text -> Result<Text,IoError>`, corresponding writes |
| `std.process` | Argument count and checked argument retrieval returning `Option<Text>` |

Console operations above append a newline. File and OS argument conversion on Windows must handle Unicode explicitly; do not rely on the active ANSI code page. Invalid text decoding and embedded-NUL paths return errors.

### 12.1 Complexity documentation

Every container operation documents its cost and assumptions:

- Array indexing/length: O(1), bounds check where applicable.
- Array push: amortized O(1), worst-case O(n) when relocating; n is current length.
- Array reserve: may relocate O(n) data; capacity and allocator behavior are visible.
- Array clone: O(n) time and O(n) new payload memory.
- Text clone: O(1) shared retain; immutable bytes.
- Text equality: worst-case O(n) bytes after length comparison; identity can short-circuit.
- Text concatenation: O(a+b) time/new bytes; repeated concatenation may be quadratic.
- Baseline integer sort: deterministic in-place heapsort, O(n log n) worst-case time, O(1) auxiliary element storage, unstable. A tuned introsort can be a later implementation revision under the same documented guarantees, with updated stack-space documentation.

Start with sorting `I64` and `U64`; floating sorting is deferred until NaN ordering is specified. No silent promise of a stable sort. Add stable sorting under a distinct API.

The compiler should eventually flag likely repeated scans/copies, but such warnings are not a global complexity proof. Do not change algorithms merely from an O-notation annotation.

## 13. Grammar implementation contract

Maintain an authoritative EBNF file in the repository and parser fixtures for every production. The sketch below fixes the main shape; the implemented grammar must also enumerate precedence, literal escapes, pattern forms, visibility, and intrinsic forms.

```ebnf
file         = module_decl, { import_decl }, { declaration } ;
module_decl  = "module", qualified_name, ";" ;
import_decl  = "import", qualified_name, ";" ;
declaration  = ["pub"], (function | record | enum | constant) ;
function     = "fn", identifier, "(", [parameters], ")",
               "->", type, [effects], block ;
parameter    = identifier, ":", parameter_type ;
parameter_type = ["&", ["mut"]], type ;
effects      = "!", "{", [effect_names], "}" ;
record       = "record", identifier, "{", [fields], "}" ;
binding      = ("let" | "var"), identifier, [":", type], "=", expression, ";" ;
return_stmt  = "return", [expression], ";" ;
assignment   = place, "=", expression, ";" ;
block        = "{", {statement}, "}" ;
```

### 13.1 Precedence, highest to lowest

1. Parenthesized expressions, literals, names, constructors.
2. Calls, indexing, field selection, postfix `?`.
3. Unary `!`, `-`, `~`, `move`, temporary `&` / `&mut` borrow forms.
4. `*`, `/`, `%`.
5. `+`, `-`.
6. Unsigned shifts `<<`, `>>`.
7. Relational `<`, `<=`, `>`, `>=`.
8. Equality `==`, `!=`.
9. Unsigned bitwise `&`, `^`, `|`, in that order.
10. Boolean `&&`, then `||`.

Assignment is a statement, not a value expression. Ranges exist only in `for` headers in the baseline. Conditional expressions have the explicit `if condition { expression } else { expression }` form. Prefix `&` is distinguishable from infix bitwise `&` by grammar position.

Parse generic type closing brackets in type context without confusing `>>` with a shift expression. Disallow arbitrary user operator definitions.

### 13.2 Parser recovery

- Recover at semicolons, declaration boundaries, and matched braces where feasible.
- Cap cascading errors per file; one malformed token should not yield hundreds of misleading diagnostics.
- Never generate native code from an error-containing typed module.
- Preserve original source ranges, comments, and tokens needed by the formatter.
- Bound parser recursion and diagnostic size for malformed or adversarial input. A compiler crash is not an acceptable syntax error.

## 14. Compiler internals and extension points

### 14.1 Components

| Component | Responsibility |
| --- | --- |
| Source manager | Immutable file snapshots, byte offsets, line tables, UTF-8 validation |
| Lexer/token stream | Tokens and trivia with spans |
| Parser / syntax tree | Full syntax including comments; recovery and concrete spelling |
| Resolver | Module graph, names, visibility, symbol identities |
| Type checker | Nominal identity, inference, operator typing, match exhaustiveness |
| Typed HIR | Structured program with resolved names, types, effects, ownership modes, specification slots |
| Ownership/effect analysis | Moves, restricted borrows, transitive effects, definite availability |
| MIR lowering | Basic blocks, explicit control flow, checks, ownership operations, cleanup edges |
| MIR verifier | Internal invariant checking before and after each transformation |
| C backend | Deterministic C17 generation and runtime calls |
| Toolchain driver | Compile/link invocation, paths, diagnostics, artifacts |
| Query/edit service | Symbol summaries and validated replacements using the same compiler services |
| Future verification adapter | HIR obligations, solver invocation, evidence and counterexamples |

Do not duplicate the resolver or type checker inside the agent-tool layer. All frontends and commands must use the same semantic services.

### 14.2 Identity and metadata

Introduce explicit `FileId`, `ModuleId`, `SymbolId`, `TypeId`, and `NodeId` types in implementation code.

- Symbol identity is stable across formatting and changes inside the same declaration body.
- Renaming or moving a declaration may change identity; report a mapping where available. Do not promise persistence across every arbitrary edit.
- AST node IDs may be snapshot-local. An external tool must also carry a document hash/version.
- Every meaningful HIR/MIR operation retains its origin span or a synthetic-origin chain.
- Synthesized drops and checks identify the originating source expression and compiler pass.

Each function summary contains:

```text
symbol_id, qualified_name, source_span, document_hash
parameter_types_and_modes, return_type, declared_effects, inferred_effects
callees, referenced_types, public_interface_hash, body_hash
allocation_summary, mutation_summary, trap_summary
specification_slots, verification_status, compiler_version, schema_version
```

In the baseline, `specification_slots` are empty and `verification_status` is `not_requested` or `unsupported`, never `proven`. Allocation summaries may contain `unknown`; absence of evidence must not become a no-allocation guarantee.

### 14.3 HIR expectations

- Preserve structured loops, calls, enum construction/matching, and explicit ownership syntax.
- Resolve numeric widths before lowering arithmetic.
- Preserve short-circuiting and source evaluation order.
- Separate optional future specifications from executable bodies.
- Expose a readable HIR dump for debugging. A serialized HIR format is versioned and internal initially, not a permanent public ABI.

### 14.4 MIR expectations

Represent explicit operations for checked arithmetic, branches, calls, bounds checks, array allocation/reserve, text retain/release, moves, drops, and traps. Record data layout decisions without losing HIR links.

Before C emission verify:

- Every block has valid terminators and successors.
- Types agree at assignments, calls, and merge points.
- No load reads an unavailable moved value.
- Every normal owned lifetime ends exactly once or transfers ownership.
- Every return and early error path has appropriate cleanup.
- No unsupported borrowed value escapes.
- Source-defined evaluation order survives lowering.

A direct LLVM backend should eventually consume MIR. A future verifier should generally consume typed HIR plus the explicit semantic operation definitions, not reverse-engineer emitted C.

## 15. Native compilation and linking

### 15.1 Baseline build strategy

Generate C17 translation units per module plus runtime sources/headers. Use deterministic mangled names derived from module/type/symbol identity, with collision handling. Never interpolate arbitrary user identifiers into C code unsanitized.

Use the Clang compiler driver to invoke LLD with the correct target startup objects and platform libraries. Calling LLD directly requires ABI and startup knowledge that the compiler driver already handles.

- Windows x64: test Clang/LLD with the selected Windows SDK and CRT. LLVM installation alone does not supply every Windows SDK component.
- Linux x64: test Clang/LLD with an available compatible sysroot/CRT and document requirements.
- Cross-compilation is not promised merely because LLD supports multiple formats.
- A native executable does not imply a fully static executable. List runtime/shared dependencies.
- Future direct object emission remains an extension, not a hidden requirement for baseline success.

### 15.2 Driver requirements

- Execute subprocesses using argument arrays, not concatenated shell strings.
- Preserve paths containing spaces and Unicode. Do not execute text embedded in project files.
- Detect missing tools and SDK components with actionable diagnostics.
- Pin or bound supported toolchain versions in CI; record exact versions in benchmark output.
- Capture exit status, stdout, and stderr with output limits.
- Support cancellation, timeouts where appropriate, and cleanup of partial artifacts.
- Preserve generated C on request and after backend failures for diagnosis.
- Translate generated-code failures back to source where possible; distinguish language errors from compiler bugs and external tool failures.
- Use source mapping or `#line` directives where suitable. Do not claim full source-level debugging until tested end to end.

### 15.3 Semantic preservation

Generated C must avoid undefined behavior for valid safe-language inputs. In particular, address signed overflow, signed-minimum division, invalid shifts, pointer arithmetic on zero-length buffers, alignment, aliasing, integer promotions, narrowing, and uninitialized union access.

Use a tag plus payload representation for enums/results. Do not assume C struct packing is identical across targets. Compute and test layout, and use fixed-width C types where applicable.

Run backend semantic fixtures at both debug and optimized settings. An optimization-level-dependent output difference for a defined program is a compiler defect.

### 15.4 Optimization policy

- Debug: prioritize diagnostics and inspectability.
- Release: enable the native backend's ordinary optimizations while retaining specified checks and numeric behavior.
- LTO: optional, measurable, and not required for baseline correctness.
- No fast-math, unchecked bounds mode, or signed-overflow assumptions that violate language semantics.
- Do not parallelize calls, reorder effects, or substitute algorithms without preserved guarantees.
- Any frontend optimization pass needs focused equivalence tests and invalidation of affected analysis caches.

## 16. Minimal C interoperability

Support an explicit manifest/header-based bridge for a small C ABI subset after the core native compiler works.

Declare the restricted external function with the following source form:

```l001
extern "C" fn l001_demo_twice(value: I64) -> I64 !{ffi};
```

The declaration has no language body. The source name is the external link symbol in the baseline; arbitrary symbol aliases are deferred. Arguments and return values must belong to the supported C ABI subset. Generate a matching C declaration and compile any required wrappers as native project sources. Compiler-reserved intrinsics use a separate internal mechanism and cannot be forged through an `extern` declaration.

- Scalars of specified width, `Unit`, and explicitly described C-compatible plain records are the first supported boundary types.
- No C++ classes, STL types, exceptions, variadic functions, callbacks, or language-owned objects across the boundary initially.
- Do not pass the private `Text` or `Array` layout to native code. Native wrappers explicitly receive pointer/length pairs internally; raw pointers remain outside ordinary baseline source.
- Document whether each wrapper borrows, copies, retains, or consumes memory. Native retention of a borrowed pointer is forbidden by safe wrapper contract.
- External calls carry `ffi` and any additional declared effects.
- Imported functions are trusted for safety and behavior; the future proof system must mark assumptions rather than claiming to have verified external code.

Unreal integration would require a separate adapter and likely C++ glue. It is a possible RFS application, not a baseline dependency.

## 17. CLI and project manifest

### 17.1 Commands

| Command | Required behavior |
| --- | --- |
| `l001c version` | Compiler, schema, and language versions |
| `l001c doctor` | Toolchain/SDK discovery and supported targets |
| `l001c init NAME` | Create a minimal local project without network access |
| `l001c check [PATH]` | Parse, resolve, type/effect/ownership-check; no user program execution |
| `l001c build [PATH] --release` | Check, lower, compile, link; no user program execution |
| `l001c run [PATH] -- ARGS` | Explicitly build and execute |
| `l001c fmt [PATH] --check` | Canonical formatting check without mutation |
| `l001c fmt [PATH]` | Explicit formatting write |
| `l001c inspect symbol NAME --json` | Signature, effects, dependencies, costs, source identity |
| `l001c inspect callers NAME --json` | Resolved caller references |
| `l001c inspect layout TYPE --json` | Target-specific layout and ownership information |
| `l001c emit [PATH] --kind hir\|mir\|c` | Inspectable intermediate output |
| `l001c edit replace --request FILE` | Version-checked replacement described in Section 19 |
| `l001c capabilities --json` | Implemented, experimental, and unsupported features |

Reserve `l001c test`, `l001c verify`, and `l001c eval` for later features. Before implementation, return an explicit unsupported-feature diagnostic and nonzero status. Do not implement success-returning placeholders.

All relevant commands support `--diagnostics text|json`. JSON diagnostics go to a documented machine-readable stream; progress chatter must not corrupt it. Human logging belongs on stderr. `run` must keep program streams distinguishable from compiler reports.

### 17.2 Manifest example

```toml
[project]
name = "array_demo"
language = "0.1"
entry = "src/main.l001"

[build]
target = "host"
profile = "debug"

[dependencies]
# Local path dependencies only in the baseline.
```

Use `l001.toml`. A lock file records exact local dependency content hashes and toolchain selection where meaningful. Network package resolution and automatic downloads are deferred. A manifest cannot request silent execution of arbitrary build scripts.

An optional `[native]` manifest table contains explicit `sources`, `include_dirs`, and `libraries` arrays. These are data passed as compiler/linker arguments, not shell commands. Source paths resolve relative to the project root; diagnose missing files. External source/include roots require explicit configuration and appear in build metadata. A small native wrapper fixture is enough to establish the first C interoperability gate; automatic header import is deferred.

### 17.3 Exit status and build reporting

Recommended stable command exit categories: 0 success; 1 source/check failure; 2 invocation/configuration failure; 3 toolchain failure; 4 internal compiler failure. `run` documents how it forwards the child process exit status and exposes structured execution metadata separately to avoid ambiguity.

Every build records source/manifest hashes, compiler version, backend version, target, flags, and generated artifact paths. Debug artifacts and caches must be scoped to the project and easy to remove.

## 18. Diagnostics for humans and agents

Provide a stable error code, clear short message, exact source span, relevant symbols/types, and optional repair suggestions. Concision must not remove information necessary to diagnose the error. A bare opaque code is insufficient for an unfamiliar model.

Illustrative JSON diagnostic schema:

```json
{
  "schema_version": 1,
  "code": "L001-TYPE-001",
  "severity": "error",
  "message": "Argument type does not match parameter type",
  "file": "src/main.l001",
  "span": {"start_byte": 120, "end_byte": 125},
  "symbol": "app.total",
  "expected": "&Array<I64>",
  "actual": "Array<I64>",
  "related": [],
  "suggestions": [
    {"kind": "borrow_argument", "applicability": "requires_validation"}
  ]
}
```

The positions above are illustrative, not references to an existing file. All offsets are zero-based UTF-8 byte offsets, end-exclusive. Human display includes one-based line/column information. Any future LSP adapter must convert to negotiated position encoding.

Required diagnostic families:

- Lexical/syntax errors and unsupported syntax.
- Unknown/inaccessible symbols and module cycles.
- Type mismatch and ambiguous inference.
- Missing effects and discarded recoverable errors.
- Use after move, illegal borrow overlap, and attempted borrow escape.
- Nonexhaustive matching and invalid control flow.
- Unsupported target, missing toolchain, and linker failures.
- Internal invariant violation, clearly distinguished from user errors.
- Future contract/cost status, never falsely reported as a compiler proof.

Suggestions are data, not commands to execute automatically. A tool-applied suggestion must pass the same edit validation as any other change.

## 19. Agent-oriented inspection and editing

These capabilities are part of the project advantage; avoid postponing every useful tool until after language expansion.

### 19.1 Context retrieval

`inspect symbol` returns a bounded summary by default: signature, parameter ownership, effects, dependencies, and known/unknown costs. A caller can explicitly request the body or a dependency's summary. Limit recursive expansion and report truncation.

Keep dependency origin names stable and searchable. Retrieve by compiler-resolved symbols rather than approximate text matching when semantics matter. Plain text source remains usable without an always-running language server.

### 19.2 Transactional replacement

Input contains a schema version, document content hash, symbol identity, and replacement declaration text. Example shape:

```json
{
  "schema_version": 1,
  "document": "src/math.l001",
  "expected_hash": "<exact current content hash>",
  "symbol": "app.math.total",
  "replacement": "<complete replacement declaration>",
  "apply": false
}
```

Procedure:

1. Resolve the document and verify its expected hash.
2. Resolve the symbol in that snapshot; reject ambiguous/missing targets.
3. Parse the replacement and stage it in an overlay.
4. Recheck the changed module and affected dependents using the same compiler services.
5. Return a bounded diff and diagnostics. Default is preview (`apply=false`).
6. If explicitly requested with `apply=true`, commit only a valid change and only if the on-disk version still matches. Use atomic file replacement.
7. On failure or conflict, preserve original source and explain the reason. Never silently overwrite another edit.

Signature changes require dependent-module rechecking. The baseline can conservatively recheck the whole project. Later incremental checking must match full checking results before being trusted.

### 19.3 Build invalidation

Use source, public interface, dependency, compiler, runtime, target, and flag hashes in cache keys. Initially favor conservative rebuilds over unsound reuse. For ordinary checking, private body changes need not invalidate unrelated type interfaces; future proofs may depend on bodies/contracts and require a larger dependency graph.

Do not reuse successful verification evidence solely because a function's signature is unchanged.

## 20. Cost transparency and performance analysis

### 20.1 Baseline reports

Expose each function's explicit clones, allocation sites, reserve/growth operations, known native/library calls, and mutation targets. A report may be conservative. Use `unknown` for unresolved/transitive costs instead of guessing.

Distinguish:

- Source-level intent, such as an explicit clone.
- Lowered operations, such as retains and cleanup.
- Backend observations, such as vectorization remarks or eliminated allocations.
- Measured runtime behavior on named inputs.

An eliminated allocation in one optimized build is not a universal language guarantee.

### 20.2 Complexity metadata extension

Reserve metadata fields for time, auxiliary space, input-size parameters, worst/average/amortized classification, and assumptions. Initially accept this information in external analysis reports or documentation, not executable source annotations.

Each complexity claim must identify its origin/status:

| Status | Meaning |
| --- | --- |
| `declared` | Human/AI-authored claim; not established by tooling |
| `library_contract` | Maintained library guarantee with stated assumptions |
| `inferred` | Static analysis result within a documented supported model |
| `measured` | Empirical growth or cost on recorded inputs; not an asymptotic proof |
| `proven` | Formal result under an explicit cost model and assumptions |
| `unknown` | Insufficient information |

Do not equate a functional-correctness proof with a complexity proof. O(n) time and O(1) additional memory require distinct obligations and a declared cost model.

### 20.3 Later warnings worth adding

- A growing text value repeatedly concatenated in a loop.
- Repeated linear membership/search inside an outer traversal.
- Deep clone inside a loop when a borrow might suffice.
- A pipeline that creates multiple temporary arrays.
- Capacity growth with a known final bound.

Report why a pattern is suspicious and include uncertainty. Do not force a hash map or another algorithm when ordering, small input size, adversarial worst-case behavior, or memory constraints could justify the original code.

## 21. Verification-ready foundations — required now

Full verification remains deferred. Its architectural foundations are:

1. Fully documented numeric, evaluation-order, ownership, effect, and failure semantics.
2. Typed HIR with source identity and preserved high-level operations.
3. Function/interface metadata that can hold preconditions, postconditions, invariants, examples, and cost claims in a later schema.
4. Separate statuses for static checking, executed tests, and formal proof.
5. Versioned analysis interfaces and dependency tracking.
6. A clean boundary between deterministic calculations and environmental interaction.
7. Compiler correctness tests, including generated-code differential tests and cleanup behavior.

Do not implement a solver, a pseudo-proof algorithm, or a hollow `verify` command to satisfy this architecture requirement. Internal metadata slots and a documented extension interface are sufficient.

Reserve the keywords `requires`, `ensures`, `invariant`, `old`, `result`, `test`, `property`, `comptime`, and `verify` for future syntax. Reject their unsupported use with a specific diagnostic. They cannot silently act as comments or be accepted without enforcement.

## 22. Future contracts, compile-time checks, and self-testing

**This section is an extension design, not baseline syntax support.** Revisit its exact grammar through an RFC before implementation.

### 22.1 Contract shape

```text
fn clamp(x: I64, low: I64, high: I64) -> I64
    requires low <= high
    ensures low <= result && result <= high
    ensures (low <= x && x <= high) implies result == x
{
    ...
}
```

Requirements:

- Specifications are pure, typed expressions in a restricted logical language.
- `result` binds the returned value; `old(...)` eventually refers to pre-state values with precisely defined snapshot semantics.
- Preconditions become obligations at callers; they are not globally assumed without checking or an explicitly recorded trust boundary.
- Postconditions are checked against every normal return; error returns require their own outcome-aware specifications.
- Runtime assertions have explicit checking policy and cannot silently disappear in release builds.
- Runtime evaluation of `old` may allocate/copy; expose that cost instead of hiding it in a contract.
- A solver's mathematical integers must not replace machine integer behavior accidentally. Encode overflow/traps or prove their absence.
- Termination, absence of runtime failure, functional correctness, and complexity are separate claims.
- For loops, require invariants/variants where the chosen proof strategy needs them. Unsupported loops return `unproven`, not success.
- Floating point, native calls, and mutable aliasing require appropriate models or an explicit unsupported result.

### 22.2 Verification outcomes

| Outcome | Required interpretation |
| --- | --- |
| `proven` | Named obligation established under listed assumptions and tool versions |
| `disproven` | A valid counterexample violates the named obligation |
| `unproven` | Timeout, unsupported construct, incomplete reasoning, or solver unknown |
| `not_requested` | No proof attempted |
| `unsupported` | Feature/backend unavailable |

Test outcomes (`passed`, `failed`, `not_run`) occupy separate fields. Compilation success cannot upgrade them. Bounded checking reports its input bounds and never masquerades as an unbounded proof.

A proof applies to the modeled source semantics and assumptions. The trusted computing base includes the frontend, encodings, solver, lowering, native backend, and runtime unless independently verified. Do not advertise machine-code verification from a source-level solver result.

### 22.3 Attached tests and generated properties

Future tests should attach to stable symbol identities, remain close to the implementation in the human view, and compile into separate test executables. They must not bloat a normal release executable by default.

Property testing should retain seeds, input generators, minimized failing cases, and execution limits. Generate boundary cases for numbers, arrays, errors, and ownership paths. Keep independently authored acceptance cases so implementation and generated tests cannot share the same unnoticed misunderstanding.

For sorting, verify both ordering and preservation of the input multiset. Length alone does not establish preservation. Stability is an additional property only when promised.

### 22.4 Compile-time evaluation

A later deterministic evaluator can execute an explicitly eligible pure subset during compilation. It needs step, recursion, memory, and output limits; checked arithmetic identical to runtime; reproducible caching; and clear errors for forbidden effects.

Do not execute arbitrary I/O, FFI, network access, or package scripts while compiling. A compile-time example is an executed test on specified inputs, not a universal proof.

### 22.5 Suggested extension order

1. Explicit runtime contracts and a dedicated attached-test command.
2. Deterministic compile-time evaluation for a small pure subset.
3. Generated property tests with shrinking.
4. Solver-backed checking for straight-line scalar code and simple branches.
5. Selected loops, arrays, and richer contracts with documented limits.
6. Formal resource/cost analysis where justified.

These can later be composed into one explicit validation command. Ordinary `build` must not begin running arbitrary user programs as a surprise after an upgrade. Any unified command must disclose which checks execute code.

## 24. Testing the compiler and runtime

The deferred language testing feature does not defer implementation testing. A compiler that miscompiles valid code can invalidate every downstream application.

### 24.1 Test layers

| Layer | Required evidence |
| --- | --- |
| Lexer/parser | Valid forms, malformed input, spans, recovery, comment preservation |
| Name/type checking | Positive and negative programs, module visibility, inference limits |
| Effects | Transitive calls, recursion, missing declarations, FFI trust reporting |
| Ownership | Moves, branch joins, loops, alias rejection, all cleanup exits |
| MIR invariants | Deliberately malformed internal fixtures rejected clearly |
| Code generation | Runtime outputs/traps match specified semantics at multiple optimization levels |
| Runtime | Allocation, text lifetime, array growth, bounds, I/O errors |
| Driver | Tool failures, SDK absence, cancellation, spaces/Unicode in paths |
| Agent tools | Accurate queries, stale-hash rejection, atomic valid edits, preserved source on failure |
| Formatter | Parse/format/parse equivalence and idempotence |

Negative fixtures assert meaningful error codes and spans rather than snapshotting every incidental sentence. Golden tests are appropriate for stable machine schemas and selected canonical formatting cases.

### 24.2 Required semantic regression cases

1. Signed maximum plus one traps in debug and release.
2. Signed minimum divided by minus one traps without native undefined behavior.
3. Negative division/remainder follows the defined rule.
4. Invalid unsigned shift count traps.
5. Short-circuit operators do not evaluate the unused branch.
6. Function arguments and record initializers run left to right.
7. Empty arrays and out-of-range indexing do not access invalid memory.
8. Array growth preserves elements and correct capacity/length.
9. UTF-8 text survives clone, move, and destruction; embedded NUL is length-preserved.
10. File APIs reject invalid paths/decoding as documented.
11. Moving a value on one branch cannot permit unsafe use at a join.
12. Loop-carried use after move is rejected.
13. Mutable aliases in the same call are rejected, including invalidating later arguments.
14. Returning an owned value transfers it without double destruction.
15. Early `Err` propagation drops every required owned local exactly once.
16. Exhaustive owned enum match transfers/drops the correct payload.
17. Calls across modules preserve ABI and effects.
18. Optimized and debug executables agree on defined outputs and trap behavior.
19. A stale edit request never overwrites a newer source version.
20. Unsupported contracts/test syntax never yields a successful verification claim.

### 24.3 Differential and fuzz testing

- Build an independent small semantic oracle for selected scalar operations, or compare against carefully written reference functions with matching checked semantics.
- Generate bounded well-typed programs for supported constructs. Compare outputs at multiple native optimization settings.
- Avoid undefined behavior in the reference implementation; plain overflowing C++ is not a correct oracle for checked language arithmetic.
- Fuzz malformed source for crashes, hangs, and excessive diagnostics with bounded resources.
- Use sanitizers on the compiler/runtime where supported. Run generated programs under sanitizers for relevant ownership and memory tests.
- Keep failure seeds and minimized reproducers in the repository.

Do not build a second full interpreter solely as a test requirement. Start with focused independent oracles and expand only for concrete coverage needs.

## 25. Benchmarks and evidence

### 25.1 AI task benchmark suite

Create a runner that accepts an external agent adapter rather than hardcoding a provider. Provider access and credentials are supplied by the operator; the compiler itself must work without a model subscription or network access.

Use independent acceptance tests hidden from the implementation context where practical. Hold some tasks out from syntax/standard-library tuning. Include multiple seeds/repeated runs and publish raw results without secrets or personal data.

Initial task families:

- Scalar algorithms and checked numeric edge cases.
- Array filtering/aggregation expressed with baseline loops.
- Sorting and binary search with duplicates and empty input.
- File-reading utility with malformed/missing input.
- Multi-module refactor that changes an error or parameter type.
- Bug repair involving ownership, bounds, or unintended copying.
- A small deterministic simulation using packed records/arrays.

Baseline language restrictions matter: do not select tasks requiring unsupported containers and count every failure as an agent defect. Conversely, do not exclude all difficult tasks to manufacture a success claim.

### 25.2 Comparison controls

Compare with Python and at least one statically typed compiled language. Add C# if relevant to the maintainer's workflow and tooling is available. Record exact implementations, versions, prompts, resources, timeouts, model settings, and native flags.

- Give competing languages equivalent libraries and documentation access.
- Count project setup and new-language reference material.
- Report cold and reused-context cases separately.
- Compare equal acceptance criteria, not lines of code.
- Report failures/timeouts as outcomes; do not discard them from averages.
- Separate model generation, reasoning where observable, tool execution, and human intervention.
- Tokenizer counts from a local approximation must be labeled as estimates unless they match the actual serving tokenizer.
- Separate experiments for syntax changes from experiments for tooling changes; otherwise attribution is impossible.
- Include maintenance tasks and growth in project size, not only initial short scripts.

### 25.3 Runtime and memory benchmarks

Use equivalent algorithms and data layouts before attributing differences to language overhead. Examples:

| Benchmark | What it probes |
| --- | --- |
| Checked integer accumulation | Arithmetic/check overhead and loop optimization |
| Packed record traversal | Layout, cache behavior, scalar versus vector operations |
| Heapsort at increasing n | Algorithm implementation and documented space behavior |
| Text concatenation versus pre-sized buffer extension later | Allocation/copy visibility and API design |
| Array growth and clone | Amortized versus worst-case operations, peak temporary memory |
| Read/parse/process file | Library overhead and I/O-dominated behavior |

For Python, distinguish ordinary Python loops from NumPy or other native kernels. For C++ comparisons, show both equivalent checked behavior and, if useful, a separately labeled unchecked lower-overhead reference. Do not claim equivalence between checked `I64` and arbitrary-precision Python integers outside a constrained input domain.

Record build time separately from execution time. Use checksums or consumed outputs to prevent dead-code elimination. Report warmup, input sizes, repeat counts, median and spread, machine details, and runtime memory measurement method. No universal performance ratio is promised.

### 25.4 Evidence gates, not invented speed targets

The first goal is correct native execution with packed types and no unexplained regressions. Establish baselines before setting numeric optimization targets. Any claimed AI advantage must reproduce on held-out tasks; any native performance claim must identify its workload.
