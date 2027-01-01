@echo off
setlocal
set "RV350_SYSTEM=win7"
call "%~dp0Run-RV350.cmd" %*
exit /b %errorlevel%
