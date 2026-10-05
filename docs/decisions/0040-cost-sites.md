# Decision 0040: Checked per-function cost sites

`l001c inspect cost MODULE.FUNCTION [PATH] --json` runs the ordinary resolver,
checker, and MIR verifier, then returns an inspection-v1 result for a checked
function or extern declaration. HIR-derived `source_intent.sites` identify
explicit clone calls, possible allocation/reserve/growth calls, assignments,
native calls, and explicit panic. `lowered_facts.sites` identify MIR clone,
conditional Text retain, drop, store, array growth/reserve, allocation-helper,
native-call, check, and trap operations. Each site has a source origin when
available. `--max-items` bounds each site list and reports omitted sites.

These are **static sites**, not dynamic event counts. An Array clone or empty
array literal can have an allocation site without allocating in a particular
execution. Text clone retains only when its backing is owned; immortal literal
backing is not retained. MIR may contain multiple cleanup sites for alternate
control-flow paths. Native C calls are marked `unknown_external` even when their
signature is known. Local callees, loops, runtime helper behavior, and native
implementations are not folded into a numerical transitive estimate.

`transitive_cost` therefore reports `unknown` for time, space, and allocation
count. `backend_observations` is `not_collected`, and `runtime_measurements` is
`not_run`. This report is neither a benchmark nor a universal time/space proof,
and compilation or passing tests cannot promote it to either. The counted
local suite checks Array and Text clones, conditional retain, reserve/growth,
mutation, drops, traps, native calls, source spans, unknown costs, schema, and
bounded output under the GCC fallback. Clang/LLD parity and runtime measurement
remain separate verifier work.
