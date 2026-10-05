# External Gate Evidence

The distributed `gates-v1.json` is a fresh-checkout template. Every gate starts
`unrun`; no private raw evidence or workstation artifacts are bundled.
This does not delete or invalidate operator-held local records. Historical
results are described in the scope notes, not fabricated as machine-validated
passes for a new host or revision.

`tests/external/gates-v1.json` contains only verifier IDs, ownership IDs, and
commands for evidence validation. It contains no ordered tasks, milestone
instructions, criteria, budgets, or repair attempts. All Bell playlists and
planning files are local-only and must never be committed.

The [Clang/LLD gate](clang-parity.md) passed locally across the full registry.
The [clean-checkout CI gate](clean-ci.md) remains unpassed after its first real
attempt failed on a missing prerequisite. Separate local
[generated-program sanitizer](m2-sanitizers.md) and
[runtime measurement](runtime-measurements.md) gates passed in their documented
scope. [Windows support](windows-scope.md) is not established.

The common runner is `tests/external/evidence.py`. Plans declare version 1,
gateId, version probes, exact argv commands with timeouts, and required relative
artifact paths. The runner records environment, status, bounded output, tool
versions, and SHA-256 artifact hashes. Missing tools, failed commands, absent
artifacts, and preexisting outputs fail closed. Validation rehashes artifacts.

```sh
python3 tests/external/evidence.py run --plan PLAN.json --workspace WORKSPACE
python3 tests/external/evidence.py validate --require-passed l001-clang-lld
```

Run each gate in a new ignored workspace. Keep resulting records and artifacts
locally for verification. A record is an audit trail, not cryptographic
attestation. CI additionally needs a real successful run URL and exact revision;
benchmarks require raw controlled measurements. Never put credentials in plans,
logs, arguments, or records. Provider runs require explicit operator approval.
