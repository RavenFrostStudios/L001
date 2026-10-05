# Decision 0042: Conservative project cache invalidation

`--incremental` is opt-in for manifest projects. Its state lives under
`build/.l001-cache/`; deleting that directory restores a cold check/build.
Each reachable module stamp records exact source-content, public-interface,
implementation-body, and import-edge hashes. The context includes compiler
version and executable content, a runtime epoch, target, profile, backend
selection, manifest/native/dependency hashes, and relevant flags. Build keys
also include the generated runtime header, backend version, stable native argv,
and output path. The generated C units and headers are regenerated on every
build; only a digest-checked native binary is reused on an exact build key.
Build metadata records the stable final artifact path rather than the PID
temporary path, so clean and incremental metadata match.

For `check`, only an exact previously successful key can skip the semantic
pass. Any changed source or context invokes the ordinary linked parser,
resolver, checker, and MIR verifier. A failed check never writes a successful
cache marker. The graph report distinguishes raw source changes, public
interface changes, and body changes. Public interface changes propagate over
both old and current import edges; private body changes invalidate only the
defining module in that graph. The current checker is whole-program, so on a
miss it conservatively rechecks every reachable module. The report states
both the minimal graph invalidation set and actual rechecked modules; it does
not claim selective semantic checking. `proof_status` is always `not_reused`.

`L001_CACHE_RUNTIME_EPOCH` is an optional cache salt for distributors/tests;
changing it forces a miss. A real compiler or embedded runtime change also
changes the compiler executable hash, and build keys hash the emitted runtime
header. The local GCC suite compares clean/incremental diagnostics and native
artifacts, private/public edits, transitive graph propagation, changed
release flags, changed runtime epoch, and a source-edited binary. These local
results do not establish Clang/LLD parity or cross-platform cache behavior.
