@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not defined LH3706_ISO set "LH3706_ISO=D:\usa_3706__x86fre.pro_longhorn.iso"
if not exist "%LH3706_ISO%" (
    echo Missing ISO: %LH3706_ISO%
    exit /b 1
)
if not exist "%~dp0runtime\qemu-img.exe" exit /b 1
if not exist "%~dp0hdd.vhd" (
    "%~dp0runtime\qemu-img.exe" create -f vpc "%~dp0hdd.vhd" 20G
    if errorlevel 1 exit /b 1
)
if not exist "%~dp0nvram.bin" (
    powershell -NoProfile -Command "$p=Join-Path (Get-Location) 'nvram.bin'; $b=New-Object byte[] 262144; for($i=0;$i -lt $b.Length;$i++){$b[$i]=255}; $f=[IO.File]::Open($p,[IO.FileMode]::CreateNew); try{$f.Write($b,0,$b.Length)}finally{$f.Dispose()}"
    if errorlevel 1 exit /b 1
)
call "%~dp0Run-Longhorn3706.cmd" --install
exit /b %errorlevel%
