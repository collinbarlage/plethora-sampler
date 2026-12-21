@echo off
rem Runs scripts\build.ps1 without needing to change PowerShell's execution policy.
rem   build                  Debug build
rem   build -Preset release  Release build
rem   build -SkipUI          C++ only, reuse ui\dist
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\build.ps1" %*
exit /b %ERRORLEVEL%
