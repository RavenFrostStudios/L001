# Decision 0047: External agent harness

The Section 25 task suite uses a versioned JSON manifest and an opt-in,
provider-neutral stdin/stdout adapter. No model SDK or credential is imported
by the compiler. Provider work is explicitly `unrun_*` until an operator
supplies an adapter, credentials, and `--execute`; `--local-adapter` marks mock
runs separately. Task prompts and starters are sent without acceptance source.
Hidden entry modules run in temporary GCC debug/release projects after an
adapter returns `completed`. This is test separation, not adversarial sandboxing.

Every outcome retains source setup, reference, prompt, wall-clock, and
adapter-reported token/tool accounting. Estimated tokens are labeled; absent
actual usage is unknown, including timeout runs. Raw JSON is secret-scrubbed
before export, while source workspaces are not safe for public release without
inspection. The manifest flags maintenance and simulation holdouts. Python and
C++ comparisons, paid provider observations, and portability remain pending.
