# 0025: External effects and local cost summaries

Function declarations accept omitted or explicit `!{io, ffi}` sets. Unknown
and duplicate names reject with source spans. The checker computes required
external effects over all function calls to a fixed point, including recursive
groups. A call uses the callee's declared contract even if its current body
does not exercise that effect. Calls into standard console, filesystem, and
process APIs require `io`; console and process calls are executable
(decision 0032), as are local filesystem calls (decision 0033).

HIR records declared and inferred external effects separately. Its
`local_allocates`, `local_mutates`, and `local_traps` flags describe direct
body operations, not a transitive resource bound. Empty external effects do
not assert no allocation, no trap, termination, or formal purity. `extern
"C"` declarations require `ffi` and are marked as trust boundaries in HIR;
their call sites are marked too. The restricted executable C bridge is
documented in decision 0034; unsupported ABI types still reject before emission.

Public interface hashes include effect tokens. Effect annotations are
compiler-checked descriptions, not operating-system permissions or a proof
that native declarations tell the truth. GCC tests cover effect propagation,
recursive stabilization, local costs, diagnostics, HIR trust markers, and
restricted local GCC FFI calls; Clang/LLD parity remains a separate gate. Local
console/process/filesystem I/O evidence does not establish platform parity.
