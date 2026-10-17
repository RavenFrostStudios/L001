# Local Handoff and Reproduction

Run these commands from the project root on Linux x86-64. Install a C++20
compiler, GCC C17, Bash, Python 3, PyYAML, ripgrep, and Bubblewrap with working
unprivileged namespaces. Observed local tool
versions were GCC/G++ 13.3, Python 3.12.3, Bash 5.2, and PyYAML 6.0.1.
CMake 3.20+ and Ninja are needed for preset builds; Clang/LLD are separate
requirements for backend parity.

```sh
c++ --version
gcc --version
python3 --version
python3 -c 'import yaml; print(yaml.__version__)'
rg --version
bash tests/all.sh
```

The aggregate builds a shared compiler, defaults to `L001_TEST_CC=gcc`, and
prints `L001_TOTAL_CASES`. Missing, failed, and zero-case suites fail.

```sh
mkdir -p build
bash tests/build_compiler.sh build/l001c
build/l001c doctor --cc gcc
build/l001c capabilities --json
```

With CMake and Ninja installed:

```sh
cmake --preset debug
cmake --build --preset debug
cmake --preset release
cmake --build --preset release
cmake --preset sanitizer
cmake --build --preset sanitizer
```

The sanitized compiler preset does not prove generated-program ownership.
Use the separate [M2 sanitizer gate](evidence/m2-sanitizers.md). The
[Clang/LLD gate](evidence/clang-parity.md) runs the complete registered suite,
not merely a compiler build or M0 probe. The manual
[workflow](../.github/workflows/external-gates.yml) has a GCC clean-checkout
job and narrower optional probes. Older successful or failed CI results do not
establish a pass for this changed revision. See [CI verification](evidence/clean-ci.md).

```sh
bash tests/external/cmake-gcc.sh
bash tests/external/clang-parity.sh
bash tests/external/m2-sanitizers.sh
bash tests/agent_harness.sh
bash tests/runtime_harness.sh
```

These commands are separate: the last two use fake adapters only. The
runtime measurement gate additionally needs GNU time and taskset and records
checked raw timings and peak RSS without performance claims.

Raw operator-held evidence is not distributed. A fresh checkout's portable
index starts unrun; gates produce new records and artifacts for that host.
Historical local results do not constitute a pass for a new checkout.
Windows remains required; this checkout does not bundle current platform or
provider acceptance records. External capability fields refer to snapshot
evidence; a successful local suite is not whole-baseline completion. Consult
[limitations](limitations.md), [dependency notices](DEPENDENCIES.md), and the
[capability snapshot](../schemas/capabilities-v1.json).
See the [technical update](technical-update.md) for local packages, library
analysis, constant tooling and the strict publication verifier boundary.
