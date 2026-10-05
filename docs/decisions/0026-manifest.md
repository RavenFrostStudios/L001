# 0026: Offline project manifests and lock inputs

`compiler/manifest` resolves a local `l001.toml` without invoking a shell,
package manager, compiler, or linker. The accepted TOML subset uses basic or
literal strings, string arrays, inline local-path tables, comments, and table
headers. Other values and unknown keys/tables fail with `L001-CONFIG` errors.
The supported schema is:

```toml
[project]
name = "app"
language = "0.1"
entry = "src/main.l001"

[build]
target = "host"
profile = "debug"

[dependencies]
lib = { path = "deps/lib" }

[native]
sources = ["native/wrapper.c"]
include_dirs = ["native/include"]
libraries = ["m", "native/libhelper.a"]
external_roots = ["../approved-native"]
```

`[dependencies.lib] path = "deps/lib"` is also accepted. Dependency paths
are local directories with their own `l001.toml`; project names must match
dependency keys. Dependencies resolve recursively and cycles reject. Build
scripts, network dependency declarations, downloads, and arbitrary TOML
extensions are not supported. `target` is currently `host`; profiles are
`debug` and `release`.

Entry and native paths resolve from the containing project root. Native
sources and include directories outside that root require an explicit
`native.external_roots` directory, itself written as a relative local path.
Canonical paths enforce containment, including through symlinks. Native
sources must be `.c` files. Libraries are either simple linker names or
existing local file paths. Source, include, and library list order is retained
because later compiler/linker arguments can be order-sensitive. These fields
remain argument data, never commands. A path with spaces is valid; shell-like
text is never interpreted.

`ResolvedManifest::lock_data()` emits deterministic TOML with normalized
paths, direct dependency content hashes (including transitive lock inputs),
entry/native file hashes, target/profile, and an unselected native toolchain by
default. The CLI supplies the selected toolchain when writing its build lock.
Hashes use FNV-1a-64 for local freshness, not adversarial integrity.
Dependency trees exclude `.git`, `build`, and `l001.lock`; symlinks inside a
dependency tree reject. The API does not write the lock file automatically.
Dependency resolution and hashing do not currently add dependency source trees
to the compiler's module loader; only modules under the entry project's
`src/` tree are compiled. A dependency manifest is not yet a cross-package
source import mechanism.
Manifest-driven CLI commands and native compilation/linking are described in
[decision 0028](0028-driver.md). `tests/manifest.sh` checks counted local parser, hash, path,
malicious-data, and lock-format cases; no network or script is run.
