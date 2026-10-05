# 0027: Deterministic C17 module units

For a linked `src/` project, type checking and MIR lowering still operate on
the deterministic linked source snapshot. The MIR verifier runs before any C
is written. Each MIR function is assigned back to its original source module
through the linked token-origin map. Generated runtime trap line numbers use
original file lines, and C definitions carry numeric original byte spans.
The MIR's explicit call and operation sequence remains the C emission order.

`build` writes `<output>.c` for the entry module and one
`<output>.units/l001_unit_N.c` for every other discovered source module,
including modules with only type declarations. Module order and unit numbers
are lexical and deterministic. `l001_runtime.h` contains the private C17
runtime and target-specific aggregate layouts; `l001_modules.h` contains
external function prototypes. Each unit includes the latter. Cross-module
calls link through those prototypes. The generated runtime helpers have
internal C linkage within each unit. This is a private compiler ABI, not a
stable public C interface.

Both module and declaration bytes are hex-encoded in linked symbol names,
with an unambiguous separator. Source identifiers cannot supply C syntax;
the lexer only admits ASCII identifier characters and later emitter names
are prefixed. Output unit filenames use deterministic ordinals, avoiding
path-length and filename collision assumptions. Native compilation receives
the source paths as argv entries, not a shell command.

`emit` remains a monolithic C view for existing inspection workflows.
On backend failure, generated C units and headers remain at the output path
and the compiler reports their location. `tests/module_backend.sh` counts
GCC multi-unit execution, C-keyword-like identifier/layout cases,
cross-module sequencing and original trap lines, deterministic output,
mangling/injection rejection, and backend-failure artifacts. Clang/LLD
parity and a stable public ABI are not claimed.
