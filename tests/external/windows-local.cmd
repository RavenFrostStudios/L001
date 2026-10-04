@echo off
rem L001 - Created by RavenFrostStudios.
rem Copyright (c) 2026 RavenFrostStudios.
setlocal
set "VS_ROOT=C:\Program Files\Microsoft Visual Studio\2022\Enterprise"
set "VCVARS=%VS_ROOT%\VC\Auxiliary\Build\vcvars64.bat"
set "NINJA_DIR=%VS_ROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"
if not exist "%VCVARS%" exit /b 20
if not exist "%NINJA_DIR%\ninja.exe" exit /b 21
call "%VCVARS%" >nul
if errorlevel 1 exit /b 22
set "PATH=%NINJA_DIR%;%PATH%"
"%NINJA_DIR%\ninja.exe" --version
if errorlevel 1 exit /b 22
for %%I in ("%~dp0..\..") do set "ROOT=%%~fI"
set "BUILD=%ROOT%\build\external-windows-local"
cmake -S "%ROOT%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Debug
if errorlevel 1 exit /b 23
cmake --build "%BUILD%" --parallel 2
if errorlevel 1 exit /b 24
"%BUILD%\l001c.exe" version
if errorlevel 1 exit /b 25
"%BUILD%\l001c.exe" doctor --cc cl
if errorlevel 1 exit /b 26
"%BUILD%\l001c.exe" build "%ROOT%\examples\m0_exit.l001" --cc cl -o "%BUILD%\m0_exit.exe"
if errorlevel 1 exit /b 27
"%BUILD%\m0_exit.exe"
if not errorlevel 43 exit /b 28
if errorlevel 44 exit /b 28
for %%P in (debug release) do (
  for %%F in (records_calls borrow_paths array_paths text_paths owned_paths error_paths) do (
    call :run_m2 %%F %%P
    if errorlevel 1 exit /b 29
  )
  for %%F in (empty_oob full_oob order_trap argument_trap) do (
    call :run_trap %%F %%P
    if errorlevel 1 exit /b 30
  )
)
"%BUILD%\l001c.exe" check "%ROOT%\tests\fixtures\m2_matrix\branch_join_move.l001" >nul 2>"%BUILD%\negative.err"
if not errorlevel 1 exit /b 31
if errorlevel 2 exit /b 31
findstr /C:"use after move" "%BUILD%\negative.err" >nul
if errorlevel 1 exit /b 31
cl /nologo /std:c++20 /EHsc /I"%ROOT%\compiler" /c "%ROOT%\tests\edit_atomic_test.cpp" /Fo:"%BUILD%\edit_atomic_test.obj"
if errorlevel 1 exit /b 32
cl /nologo /std:c++20 /EHsc /I"%ROOT%\compiler" /c "%ROOT%\compiler\edit.cpp" /Fo:"%BUILD%\edit_for_test.obj"
if errorlevel 1 exit /b 32
cl /nologo /std:c++20 /EHsc /I"%ROOT%\compiler" /c "%ROOT%\compiler\source.cpp" /Fo:"%BUILD%\source_for_test.obj"
if errorlevel 1 exit /b 32
link /nologo /OUT:"%BUILD%\edit_atomic_test.exe" "%BUILD%\edit_atomic_test.obj" "%BUILD%\edit_for_test.obj" "%BUILD%\source_for_test.obj"
if errorlevel 1 exit /b 32
"%BUILD%\edit_atomic_test.exe" "%BUILD%\edit-source.txt"
if errorlevel 1 exit /b 33
echo L001_WINDOWS_LOCAL_CASES=23
exit /b 0

:run_m2
set "PROFILE_FLAG="
if "%~2"=="release" set "PROFILE_FLAG=--release"
"%BUILD%\l001c.exe" build "%ROOT%\tests\fixtures\m2_matrix\%~1.l001" --cc cl %PROFILE_FLAG% -o "%BUILD%\%~1-%~2.exe"
if errorlevel 1 exit /b 1
"%BUILD%\%~1-%~2.exe"
if errorlevel 1 exit /b 2
exit /b 0

:run_trap
set "PROFILE_FLAG="
if "%~2"=="release" set "PROFILE_FLAG=--release"
"%BUILD%\l001c.exe" build "%ROOT%\tests\fixtures\m2_matrix\%~1.l001" --cc cl %PROFILE_FLAG% -o "%BUILD%\%~1-%~2.exe"
if errorlevel 1 exit /b 1
"%BUILD%\%~1-%~2.exe" >"%BUILD%\trap.out" 2>"%BUILD%\trap.err"
if not errorlevel 101 exit /b 2
if errorlevel 102 exit /b 2
findstr /C:"L001 runtime trap at source line" "%BUILD%\trap.err" >nul
if errorlevel 1 exit /b 3
exit /b 0
