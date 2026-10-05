# Clean-checkout GCC CI Gate

The first real committed clean-checkout run built the debug compiler but
failed M0 because ripgrep was absent. The workflow now declares that
prerequisite. No complete aggregate count or clean-checkout pass is claimed;
the repair must pass a new committed run.

The manual workflow is `.github/workflows/external-gates.yml`, with job
`linux-gcc-clean-checkout`. It installs prerequisites, checks clean state,
records the revision and tool versions, builds the debug compiler, and runs
the complete counted GCC suite. No required suite may be skipped to pass CI.

After an approved commit/push and real successful run, verify from a clean
checkout of the exact recorded revision. Supply an Actions-read credential
privately through `GH_TOKEN`; never write it to a tracked file or command log.

```sh
export L001_CI_REPOSITORY=OWNER/REPOSITORY
export L001_CI_RUN_ID=RUN_ID
bash tests/external/verify-ci.sh clean-gcc
python3 tests/external/evidence.py validate --require-passed l001-clean-ci
```

The verifier requires matching origin, clean worktree, exact head revision,
successful prerequisite/build/suite steps, and one positive aggregate count.
It retains the run URL, raw job/run JSON, logs, versions, hashes, and count.
Dirty local results, absent credentials, failed or missing jobs, mismatched
revisions, and zero-case runs cannot pass. Private historical records are not
distributed; the checkout template remains unrun until independently verified.
