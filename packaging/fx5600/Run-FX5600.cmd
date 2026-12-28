@echo off
setlocal
cd /d "%~dp0"
if not defined NV31_DISK set "NV31_DISK=%~dp0disk.vhd"
if not defined NV31_DISK_FORMAT set "NV31_DISK_FORMAT=vpc"
if not defined NV31_VBIOS set "NV31_VBIOS=%~dp0firmware\nv31.rom"
if not defined NV31_RENDERER set "NV31_RENDERER=on"
for %%F in ("%~dp0qemu-system-x86_64.exe" "%~dp0firmware\bios.bin" "%NV31_VBIOS%" "%NV31_DISK%") do (
    if not exist "%%~F" (
        echo Missing required file: %%~F
        echo See README-FX5600.zh-CN.md for setup.
        exit /b 1
    )
)
if /i "%~1"=="--check" (
    echo FX5600 runtime files found. QEMU was not started.
    exit /b 0
)
"%~dp0qemu-system-x86_64.exe" ^
    -name "KT600 - Experimental FX5600" ^
    -machine kt600,mc97=off,printer=off,x-via-fixed-irq-routing=on ^
    -accel tcg,thread=multi -m 1024 -smp 1 ^
    -L "%~dp0pc-bios" -bios "%~dp0firmware\bios.bin" ^
    -vga none ^
    -device "nv31-vga,id=nv31,addr=3,romfile=%NV31_VBIOS%,vulkan=%NV31_RENDERER%" ^
    -drive "file=%NV31_DISK%,format=%NV31_DISK_FORMAT%,if=ide,index=0" ^
    -boot order=c,menu=on -nic none ^
    -display sdl,gl=off -serial none -monitor stdio ^
    -rtc base=2004-05-01T12:00:00,clock=host ^
    %*
exit /b %errorlevel%
