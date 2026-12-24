@echo off
setlocal DisableDelayedExpansion
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install.ps1" %*
set "FOUNDER_INSTALL_EXIT=%ERRORLEVEL%"
if not "%FOUNDER_INSTALL_EXIT%"=="0" echo Installation failed. See the output above.
pause
exit /b %FOUNDER_INSTALL_EXIT%
