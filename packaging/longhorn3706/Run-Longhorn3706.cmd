@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not defined LH3706_ISO set "LH3706_ISO=D:\usa_3706__x86fre.pro_longhorn.iso"
if not defined LH3706_RTC set "LH3706_RTC=2002-11-01T12:00:00"
if not defined LH3706_ACCEL set "LH3706_ACCEL=whpx"
if not defined NV31_RENDERER set "NV31_RENDERER=on"
if not defined NV31_VBIOS set "NV31_VBIOS=%~dp0runtime\nv31-whpx-fastpost.rom"
set "QEMU=%~dp0runtime\qemu-system-x86_64.exe"
set "BOOT=order=c,menu=on"
set "CD=if=none,id=cd,media=cdrom"
if exist "%LH3706_ISO%" set "CD=if=none,id=cd,media=cdrom,format=raw,readonly=on,file=%LH3706_ISO%"
for %%F in ("%QEMU%" "%NV31_VBIOS%" "%~dp0runtime\bios.bin" "%~dp0runtime\pc-bios\vgabios.bin") do (
    if not exist "%%~F" (
        echo Missing required file: %%~F
        exit /b 1
    )
)
if /i "%~1"=="--check" (
    echo Longhorn 3706 runtime files found. QEMU was not started.
    echo RTC: %LH3706_RTC% / Accelerator: %LH3706_ACCEL% / Vulkan: %NV31_RENDERER%
    if not exist "%~dp0hdd.vhd" echo Disk not created yet. Run Install-Longhorn3706.cmd first.
    exit /b 0
)
if /i "%~1"=="--install" (
    if not exist "%LH3706_ISO%" (
        echo Missing ISO: %LH3706_ISO%
        exit /b 1
    )
    echo WARNING: The supplied D: ISO was found truncated during preparation.
    echo See README-Longhorn3706.zh-CN.md before continuing installation.
    set "BOOT=order=c,once=d,menu=on"
)
for %%F in ("%~dp0hdd.vhd" "%~dp0nvram.bin") do (
    if not exist "%%~F" (
        echo Missing file: %%~F
        echo Run Install-Longhorn3706.cmd first.
        exit /b 1
    )
)
echo Longhorn 3706 / FX5600 / RTC %LH3706_RTC% / network disabled
echo Monitor: help, info pci, system_powerdown
"%QEMU%" ^
    -name "MoeRain C-KT600L - Longhorn 3706 - FX5600" ^
    -machine kt600,mc97=off,printer=off,x-via-fixed-irq-routing=on ^
    -accel %LH3706_ACCEL% -m 1G -smp 1 ^
    -L "%~dp0runtime\pc-bios" ^
    -drive "if=pflash,format=raw,readonly=on,file=%~dp0runtime\bios.bin" ^
    -drive "if=pflash,format=raw,file=%~dp0nvram.bin" ^
    -rtc base=%LH3706_RTC%,clock=vm,driftfix=none ^
    -drive "if=none,id=hda,format=vpc,file=%~dp0hdd.vhd" ^
    -device ide-hd,drive=hda,bus=ide.0 ^
    -drive "%CD%" -device ide-cd,drive=cd,bus=ide.1 ^
    -boot %BOOT% -nic none -audio sdl ^
    -vga none ^
    -device "nv31-vga,id=nv31,addr=3,romfile=%NV31_VBIOS%,vulkan=%NV31_RENDERER%" ^
    -device usb-tablet -display sdl,gl=off -monitor stdio
exit /b %errorlevel%
