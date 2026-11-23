# Decision 0065: Compiler Modularization and Table-Driven Built-in Registry

L001 - Created by RavenFrostStudios.
Copyright (c) 2026 RavenFrostStudios.

## Context

After landing owned `Array<T>` elements, `File`, `Tensor`, `match` expressions,
`Map<K, V>`, and `std.json`/`Json`, `compiler/mir.cpp` had grown to 5,301 lines
mixing MIR lowering, layout/verification, and C17 code generation in a single
translation unit, while handle metadata (`File`, `Tensor`, `Json`) and
qualified built-in enum whitelists (`NumericError`, `Utf8Error`, `TensorError`,
`JsonError`, `JsonKind`) were repeated across multiple compiler files.

## Decision

1. **Table-driven built-in handle & qualified-enum registry** (`compiler/builtins.hpp`):
   - Centralizes `BuiltinHandleSpec kBuiltinHandles[]` (`File`, `Tensor`, `Json`
     with C17 type, size, alignment, and cloneability) and
     `kQualifiedBuiltinEnums[]` (`NumericError`, `Utf8Error`, `TensorError`,
     `JsonError`, `JsonKind`).
   - Eliminates duplicated per-handle and per-enum conditionals across
     `compiler/semantic.cpp`, `compiler/main.cpp`, and the MIR passes.
2. **Modularized MIR pipeline** (`compiler/mir_internal.hpp`,
   `compiler/mir_lower.cpp`, `compiler/mir_verify.cpp`, `compiler/mir.cpp`):
   - `compiler/mir_lower.cpp`: HIR-to-MIR lowering (`lower_m0_mir`).
   - `compiler/mir_verify.cpp`: target layout computation and MIR verifier
     (`mir_builtin_dimensions`, `compute_mir_layouts`, `verify_mir`).
   - `compiler/mir.cpp`: C17 backend emitter (`emit_mir_c_sections`,
     `emit_mir_c`, preserving Windows binary stream guards).
3. **Extracted capabilities registry & frontend/typechecker** (`compiler/capabilities.hpp`,
   `compiler/checker.hpp`, `compiler/checker.cpp`):
   - Separates machine-readable capability serialization and the entire M0 parser
     + type/ownership/effect checker (`l001::check_program`) from the CLI driver
     in `compiler/main.cpp` (reducing `main.cpp` from ~4,866 lines to ~1,840 lines).
4. **Build lockstep**:
   - Updated `CMakeLists.txt`, `tests/build_compiler.sh`, `tests/mir.sh`, and
     `tests/json_diagnostics.sh` in exact lockstep (verified by
     `tests/local_handoff.sh`, `tests/mir.sh`, `tests/json_diagnostics.sh`, and
     `tests/external_windows.sh`).
