# Agent task harness

`tasks.json` defines the seven Section 25.1 task families. Each starter is a
candidate-only `src/` tree. Acceptance programs live separately under
`acceptance/`; `run.py` sends neither their paths nor their contents in the
adapter request. The checker replaces a hidden `main.l001` in a temporary
project and requires GCC debug and release builds and zero-status, silent runs.
This separation is a benchmark convention, **not a filesystem security
sandbox**: an adapter with arbitrary local file access could inspect the repo.
Holdout tasks are flagged in the manifest for future syntax/library tuning.

Default invocation plans work but executes no adapter or provider:

```sh
python3 benchmarks/agent/run.py --output /tmp/l001-agent-plan
```

Run the offline smoke adapter (after building `l001c`):

```sh
bash tests/build_compiler.sh /tmp/l001-agent-compiler
python3 benchmarks/agent/run.py --output /tmp/l001-agent-mock \
  --tasks scalar_checked_edges --seeds 1,2,3,4 --repeats 2 \
  --contexts cold,reused --timeout-ms 700 \
  --adapter-command /usr/bin/python3 \
  --adapter-arg "$PWD/benchmarks/agent/fake_adapter.py" \
  --compiler /tmp/l001-agent-compiler --execute --local-adapter
```

For a real external adapter, remove `--local-adapter`, set
`--credential-env NAME` to an environment variable holding the operator's
credential, and pass `--execute`. Without all three opt-ins (command,
credential variable with a value, execute), `provider_work` remains `unrun_*`.
Never put credentials in argv or task prompts. No provider is bundled or called
by the local test suite. The mock-only status never counts as provider evidence.
The runner rejects plans above 1,000 attempts to limit accidental provider spend.

The adapter is an argv subprocess, not a shell command. It receives one JSON
request on stdin containing `protocol_version: 1`, task ID/family, prompt,
absolute isolated workspace path, integer seed, repeat, context mode,
session key, and selected `{path,text}` references. It may edit only candidate
files in `workspace/src`; the checker rejects symlinks, non-L001 files, and
candidate `main.l001`. It must emit a single JSON object on stdout with
`protocol_version: 1`, `status: "completed"` or `"failed"`, and optional
`usage` (`prompt_tokens`, `completion_tokens`, `reasoning_tokens`, `tool_calls`,
`tool_time_ms`, `model_time_ms`, `human_time_ms`) and `raw` provider data.
Actual usage is adapter-reported and unverified; absent fields remain unknown.
Only hidden acceptance can turn `completed` into `passed`.
An optional `--model-settings-file` JSON object records and forwards model,
version, sampling, and other operator settings without placing them in argv.
The adapter must persist/reuse context externally by `session_key`; the runner
starts a fresh subprocess per task and does not claim reuse when an adapter
ignores that key.

`summary.json` records every planned and executed attempt, including failure
and timeout counts; `raw/*.json` contains redacted requests, process output,
adapter response, acceptance detail, and per-attempt accounting. `workspaces/`
contains candidate source and is not redacted; keep runs in a private location
and inspect them before publication. Known secret keys, bearer/API-key patterns,
and the configured credential value are redacted from exported JSON. This is
best-effort scrubbing, not a guarantee against arbitrary personal data in
free-form output. Prompt/reference token counts use a labeled bytes/4 estimate,
not the provider tokenizer. The aggregate sums all attempted runs, including
failure/timeout work. Cold context resends references for each task; reused
context sends each reference once per seed/repeat session. Setup bytes/time,
reference load/bytes, adapter wall time, acceptance wall time, and reported
tool/model/human time are distinct; hidden acceptance cost is not model cost.

This is an L001-only local harness. Python and C++ comparison tasks, equivalent
library/reference access, operator model settings, and paid-provider runs remain
unrun. The file error-code fixture targets the current Linux/GCC development
environment and needs a platform-specific verifier elsewhere. Do not infer
agent superiority, runtime parity, or general reliability from the mock smoke.
