# Windows Acceptance Scope

The owner explicitly requires Windows support. The acceptance target is
Windows Server 2022 x64 with MSVC C17/C++20, debug and release. Support is
not established by compiler-only probes, a WSL run, or local smoke tests.

The earlier optional probe failed at exit 20 because its fixed Visual Studio
installation path was absent. Scripts now discover installed x64 tools with
`vswhere`. Native local testing covers 66 matrix cases, but those local results
do not replace independent CI for a clean committed revision.

`tests/external/windows-matrix.cmd` builds both compiler profiles and runs
counted scalar, ownership/Text/Array/Result, trap, module, std I/O/process/fs,
C bridge, target-private layout and tooling paths. It retains exact commands,
host/tool versions, statuses, raw streams and artifact hashes. CI pins
`windows-2022` and uploads the matrix artifacts, including failure reports.

After owner-approved commit/push/dispatch, verify a real successful run from
a clean checkout of the recorded revision using privately supplied
`GH_TOKEN`, `L001_CI_REPOSITORY` and `L001_CI_RUN_ID`:

```sh
bash tests/external/verify-ci.sh windows-scope
python3 tests/external/evidence.py validate --require-passed l001-windows-scope
```

The verifier fetches authenticated run/job logs and the actual artifact archive.
Missing credentials/tools/artifacts, failed or skipped steps, omitted modes
or cases, changed hashes, wrong revisions, dirty local runs and WSL hosts fail.
Offline rejection fixtures never establish external support.

The built-in capability snapshot remains conservative pending real acceptance
and later evidence reconciliation. A fresh checkout's index starts `unrun`;
operator-held evidence is not bundled as a fabricated checkout pass. Any
later support claim is limited to the recorded target, toolchain and matrix;
there is no stable public Windows ABI or universal Windows-version claim.
See the [decision](../decisions/0053-windows-native-matrix.md).
