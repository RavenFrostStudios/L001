@echo off
rem L001 - Created by RavenFrostStudios.
rem Copyright (c) 2026 RavenFrostStudios.
setlocal
call "%~dp0windows-env.cmd"
if errorlevel 1 exit /b %errorlevel%
for %%I in ("%~dp0..\..") do set "ROOT=%%~fI"
if not defined L001_WINDOWS_WORKSPACE set "L001_WINDOWS_WORKSPACE=%ROOT%\build\windows-evidence\data"
if not "%~1"=="" set "L001_WINDOWS_WORKSPACE=%ROOT%\build\windows-evidence\%~1"
python "%ROOT%\tests\external\windows_matrix.py" --source-root "%ROOT%" --workspace "%L001_WINDOWS_WORKSPACE%"
exit /b %errorlevel%
