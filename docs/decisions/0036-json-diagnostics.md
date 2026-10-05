# 0036: Versioned diagnostics output

`--diagnostics text|json` is accepted before or after relevant command options.
Text remains the default. JSON mode writes exactly one UTF-8 object on stdout
matching `schemas/diagnostics-v1.json`, with `schema_version: 1`, process
`status`, and an array of diagnostics. Source spans are zero-based byte offsets
with an exclusive `end`; line/column fields are one-based byte positions for
human display. Unlocated configuration, toolchain, runtime, or internal errors
have a null span. Codes are stable within the v1 schema: existing syntax,
effect, module, FFI, and other coded families are preserved; uncoded source
checks receive a stable lexer, ownership, type, or generic checker family.

Each diagnostic has a severity, category, message, optional file/span, related
messages, and at most three short suggestions. Native compiler and executed
program streams remain distinct as bounded `program_streams.stdout_base64`
and `program_streams.stderr_base64` fields; compiler/toolchain logs, HIR/interface
dumps, and doctor/init progress go to stderr in JSON mode. `emit` carries generated C in the JSON `generated_c`
field instead of writing a second stdout document. A nonzero `run` status is
reported as a runtime-category diagnostic while preserving the program status.
Text mode keeps its existing output. JSON does not claim that external native
compiler messages have been translated into L001 source spans; generated C is
retained and named as related context on backend failure.

`tests/json_diagnostics.sh` validates success and representative syntax,
type, effect, FFI, module, UTF-8, configuration, toolchain, runtime, and
internal errors against the versioned schema. An internal failure is injected
only in a separately compiled test binary. This slice does not implement
formatting, symbol inspection, edit transactions, or Clang/LLD parity.
