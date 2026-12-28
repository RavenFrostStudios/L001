# Dependency Notices

The compiler source uses C++20 and its standard library. Generated programs
use C17, the platform C library/math library, and the selected C compiler and
linker. The current subprocess, filesystem, and layout development path is
Linux x86-64/POSIX. No third-party source library is vendored in this tree.

| Component | Role | Local/CI requirement |
| --- | --- | --- |
| GCC/G++ | Local fallback C17 backend and C++20 compiler; debug/release GCC test path | Required for `bash tests/all.sh` |
| Bash and Python 3 | Counted test and benchmark harnesses | Required for `bash tests/all.sh` |
| Bubblewrap | External Linux isolation utility for agent fixture execution; no host fallback | Required with working unprivileged namespaces for the complete local suite; CI installs `bubblewrap` |
| [PyYAML 6](https://github.com/yaml/pyyaml) (MIT) | Parse the manual CI workflow in the static handoff suite | Test-only prerequisite; CI installs `python3-yaml` |
| CMake 3.20+ and Ninja | Optional configured debug/release/sanitizer C++ builds | Required for presets and configured CI jobs; tool availability is environment-specific |
| Clang and LLD | Approved C17 backend/linker parity gate | Externally installed tools; acceptance is source/target-specific |
| [GitHub Actions checkout v7](https://github.com/actions/checkout) (MIT) and hosted runners | Manual clean-checkout and platform probes | Remote CI configuration; historical runs do not verify a changed revision |
| Native manifest libraries | Explicit user-supplied C sources/includes/libraries | Not bundled, downloaded, or trusted by the compiler |

| [UCI Iris dataset](https://doi.org/10.24432/C56C76) (`examples/iris_classifier/data/iris.csv`, CC BY 4.0) | Unmodified `bezdekIris.data` fixture for the Iris classifier example | Bundled example data with attribution in `examples/iris_classifier/README.md` |
| [Gradle Wrapper](https://gradle.org/) (`examples/android_token_demo/gradle/wrapper/gradle-wrapper.jar`, Apache-2.0) | Pinned Gradle 8.9 wrapper for optional Android APK builds | Optional Android example build tool |

The Python benchmark harnesses use the standard library except for the
test-only workflow YAML parser above. The local fake adapters are not model or
benchmark dependencies. No network package resolution is performed by the
compiler. Original L001 code is dual-licensed under Apache-2.0 or MIT (see
`LICENSE-APACHE` and `LICENSE-MIT`); bundled third-party data and tools retain
their own licenses noted above.
