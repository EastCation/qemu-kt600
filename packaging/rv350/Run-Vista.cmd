@echo off
setlocal
set "RV350_SYSTEM=vista"
call "%~dp0Run-RV350.cmd" %*
exit /b %errorlevel%
