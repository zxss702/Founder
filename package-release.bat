@echo off
setlocal DisableDelayedExpansion
set "PSModulePath="
if not "%~1"=="" goto :run_with_args

set "FOUNDER_VER="
set /p "FOUNDER_VER=Enter release version (e.g. 1.0.1 or 1.0.1.0, press Enter for 1.0.0): "
if "%FOUNDER_VER%"=="" set "FOUNDER_VER=1.0.0"
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\msix\Package-Release.ps1" -Version "%FOUNDER_VER%"
goto :done

:run_with_args
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\msix\Package-Release.ps1" %*

:done
set "FOUNDER_EXIT=%ERRORLEVEL%"
if not "%FOUNDER_EXIT%"=="0" echo Packaging failed. See the output above.
if not defined FOUNDER_MSIX_NO_PAUSE pause
exit /b %FOUNDER_EXIT%
