@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not defined CDDA_DISK set "CDDA_DISK=%~dp0hdd.vhd"
if not defined CDDA_DISK_FORMAT set "CDDA_DISK_FORMAT=vpc"
if not defined CDDA_IMAGE set "CDDA_IMAGE=%~dp0AudioCd.mds"
if not defined CDDA_NVRAM set "CDDA_NVRAM=%~dp0nvram.bin"
if not defined CDDA_ACCEL set "CDDA_ACCEL=whpx"
if not defined NV31_RENDERER set "NV31_RENDERER=on"
if not defined NV31_RENDER_THREAD set "NV31_RENDER_THREAD=off"
if not defined NV31_VBIOS set "NV31_VBIOS=%~dp0runtime\nv31-whpx-fastpost.rom"
set "TITLE=KT600 - NV31 - CDDA - VIA AC97"
set "SOUND=-audio sdl"
if /i "%~1"=="--hda" (
    set "TITLE=KT600 - NV31 - CDDA - Intel HDA"
    set "SOUND=-audio sdl -global vt8237-isa.x-ac97-enabled=off -device intel-hda,id=ich6,addr=2 -device hda-output,bus=ich6.0"
)
for %%F in ("%~dp0runtime\qemu-system-x86_64.exe" "%~dp0runtime\bios.bin" "%~dp0runtime\pc-bios\vgabios.bin" "%NV31_VBIOS%" "%CDDA_DISK%" "%CDDA_IMAGE%") do (
    if not exist "%%~F" (
        echo Missing required file: %%~F
        echo See README-CDDA.zh-CN.md for setup.
        exit /b 1
    )
)
echo %TITLE% / %CDDA_ACCEL% / Vulkan: %NV31_RENDERER%
echo Disk and NVRAM writes are temporary. The CD image is read-only.
if /i "%~1"=="--check" exit /b 0
if /i "%~2"=="--check" exit /b 0
if not exist "%CDDA_NVRAM%" (
    powershell -NoProfile -Command "$b=New-Object byte[] 262144; for($i=0;$i -lt $b.Length;$i++){$b[$i]=255}; $f=[IO.File]::Open($env:CDDA_NVRAM,[IO.FileMode]::CreateNew); try{$f.Write($b,0,$b.Length)}finally{$f.Dispose()}"
    if errorlevel 1 exit /b 1
)
echo In Windows, run: wmplayer /device:AudioCD d:\
echo Monitor: help, info pci, system_powerdown
"%~dp0runtime\qemu-system-x86_64.exe" ^
    -name "%TITLE%" ^
    -machine kt600,mc97=off,printer=off,x-via-fixed-irq-routing=on ^
    -accel %CDDA_ACCEL% -m 1G -smp 1 ^
    -L "%~dp0runtime\pc-bios" ^
    -drive "if=pflash,format=raw,readonly=on,file=%~dp0runtime\bios.bin" ^
    -drive "if=pflash,format=raw,snapshot=on,file=%CDDA_NVRAM%" ^
    -rtc base=localtime,clock=vm,driftfix=none ^
    -drive "if=none,id=hda,format=%CDDA_DISK_FORMAT%,snapshot=on,file=%CDDA_DISK%" ^
    -device ide-hd,drive=hda,bus=ide.0 ^
    -drive "if=none,id=cd,media=cdrom,format=cdda,readonly=on,file=%CDDA_IMAGE%" ^
    -device ide-cd,drive=cd,bus=ide.1 ^
    -boot order=c,menu=on -nic none %SOUND% ^
    -vga none ^
    -device "nv31-vga,id=nv31,addr=3,romfile=%NV31_VBIOS%,vulkan=%NV31_RENDERER%,x-render-thread=%NV31_RENDER_THREAD%" ^
    -device usb-tablet -display sdl,gl=off -monitor stdio
exit /b %errorlevel%
