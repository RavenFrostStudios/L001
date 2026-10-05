# 0035: M3 local integration gate

`tests/m3_integration.sh` runs a manifest application with `app`,
`app.compute`, `app.io`, and `app.native` in separate source files. GCC debug
and release builds execute the same program. The application checks all six
required standard modules through observable contracts:

| Module | Counted application contract |
| --- | --- |
| `std.array` | sort and length affect the computed result; byte-array read checks length and contents |
| `std.text` | UTF-8/NUL byte length, equality, and numeric-label concatenation are checked |
| `std.num` | valid/invalid decimal parse and numeric formatting affect status/output |
| `std.console` | exact stdout and stderr lines are asserted |
| `std.fs` | Text write/read and byte read round-trip; missing-file and directory-write errors return `Err` |
| `std.process` | argument count, present argument, and out-of-range `None` are checked |

The imported native module declares `ffi` and calls a manifest-supplied C
twice function; the entry function declares propagated `io` and `ffi`.
Negative fixtures reject missing modules, local manifest dependencies and
native files, missing transitive effects, and an owned Text FFI signature
before C emission. A missing C link symbol reports a backend failure while
retaining generated C. The local dependency manifest is resolved and hashed
in metadata/lock data but its source is not linked; this is an explicit
current limitation, not a cross-package compilation claim.

This gate establishes the tested Linux-host GCC development path only. It
does not discharge the separate M2 sanitizer gate, Clang/LLD parity, Windows
support, other-target record ABI compatibility, or native-code safety.
