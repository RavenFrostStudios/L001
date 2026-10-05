# Windows Native Acceptance Scope

The owner explicitly requires Windows support in the baseline. A compile-only
probe, a WSL Linux run, or a scope deferral cannot satisfy that requirement.

The acceptance target is native Windows Server 2022 x64, MSVC C17 and C++20,
with both debug and release compiler builds and generated executables. The
matrix includes scalars, ownership/Text/Array/Result paths, traps, modules,
standard streams/process/filesystem, a C bridge, target-private layout, and
formatter/inspection/edit/emit/incremental paths. It is a bounded acceptance
matrix, not a claim about every Windows version, toolchain or program.

The original optional CI probe failed at exit 20 because its fixed Visual
Studio 2022 Enterprise path was absent on the then-current `windows-latest`
image. Both probe scripts now discover the installed x64 tools using
`vswhere`; CI pins `windows-2022` and retains the actual installed versions.

Compiler and MSVC-generated programs embed an active UTF-8 process manifest.
This requires Windows 10 version 1903 or later / Windows Server 2022 or later;
the matrix still determines the verified target. CMake merges the compiler
manifest as a target source, avoiding duplicate embedded-manifest resources.
Generated programs preserve LF/newline and embedded-NUL stream bytes using
binary stdout/stderr; this does not require a terminal to display arbitrary
bytes. Native tool logs go to compiler stderr rather than program stdout.
Microsoft documents the [UTF-8 process code page](https://learn.microsoft.com/en-us/windows/apps/design/globalizing/use-utf8-code-page)
and [manifest linker inputs](https://learn.microsoft.com/en-us/cpp/build/reference/manifestinput-specify-manifest-input).

Native libraries in manifests remain target-specific argument data. The
Windows M3 matrix uses the CRT math functions without the Linux `m` library;
the compiler never silently drops a user-specified native library. `IoError`
uses host errno values: Windows EILSEQ is probed from the actual CRT rather
than forcing the Linux value into Windows. The original Linux fixtures and
their errno assertions remain unchanged.

The verifier requires a real successful private-repository Actions run from
the exact clean committed revision, native Windows host markers, every
registered family in both modes, successful required steps, and downloaded
artifacts whose report and file hashes match the authenticated job log.
Offline fixtures only test rejection behavior; they cannot establish support.
Until that gate passes, Windows capability remains unsupported. Any support
claim afterwards is limited to the recorded target/toolchain and matrix;
there is no stable Windows public ABI or universal platform-parity claim.
