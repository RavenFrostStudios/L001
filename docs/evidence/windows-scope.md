# Windows Scope and Verification

Windows is in the intended baseline but remains unsupported as an independently
verified target. The optional `windows-compile-probe` CI job builds the compiler
and runs a counted generated-program matrix. No real Windows CI acceptance
run has been established.

A historical local MSVC probe passed 23 compiler/generated-program/edit cases,
including debug/release programs and expected traps. That narrow result does
not verify Windows native FFI, aggregate layout parity, UTF-8 filesystem paths,
or the complete tool-command matrix. It is not a full CI support claim.

The probe exposed POSIX process dependencies and GCC overflow builtins in
generated C. A guarded Win32 process path and portable checked arithmetic
enabled the local probe. These repairs alone do not establish platform parity.

`tests/external/windows-local.cmd` requires the relevant Visual Studio build
environment, CMake, and Ninja. A future independently passing Windows
build-and-program matrix for an exact committed revision is required before
capabilities can report support. A compile-only probe is insufficient.
