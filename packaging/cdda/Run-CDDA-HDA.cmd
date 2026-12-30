@echo off
call "%~dp0Run-CDDA-Test.cmd" --hda "%~1"
exit /b %errorlevel%
