@echo off
setlocal
set "RV350_SYSTEM=longhorn5219"
if not defined RV350_ACCEL set "RV350_ACCEL=tcg"
call "%~dp0Run-RV350.cmd" %*
exit /b %errorlevel%
