@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not defined RV350_SYSTEM set "RV350_SYSTEM=vista"
if not defined RV350_BASE set "RV350_BASE=%~dp0hdd.vhd"
if not defined RV350_BASE_FORMAT set "RV350_BASE_FORMAT=vpc"
if not defined RV350_DISK set "RV350_DISK=%RV350_BASE%"
if not defined RV350_DISK_FORMAT set "RV350_DISK_FORMAT=%RV350_BASE_FORMAT%"
if not defined RV350_ACCEL set "RV350_ACCEL=whpx"
if not defined RV350_NVRAM set "RV350_NVRAM=%~dp0data\%RV350_SYSTEM%-nvram.bin"
if not defined RV350_VBIOS set "RV350_VBIOS=%~dp0rv350.rom"
if not defined RV350_RENDERER set "RV350_RENDERER=on"
if not defined RV350_NIC set "RV350_NIC=rtl8139"
set "RV350_COMPAT="
if /i "%RV350_SYSTEM%"=="win7" set "RV350_COMPAT=,vmport=off"
if not defined RV350_CPU if /i "%RV350_ACCEL%"=="tcg" set "RV350_CPU=athlon-xp"
if not defined RV350_CPU if /i "%RV350_SYSTEM%"=="win7" set "RV350_CPU=host,vmware-cpuid-freq=off"
if not defined RV350_CPU set "RV350_CPU=host"
if not defined SDL_RENDER_DRIVER set "SDL_RENDER_DRIVER=software"
for %%F in ("%~dp0runtime\qemu-system-x86_64.exe" "%~dp0runtime\qemu-img.exe" "%~dp0runtime\bios.bin" "%RV350_VBIOS%") do (
    if not exist "%%~F" (
        echo Missing required file: %%~F
        echo See README-RV350.zh-CN.md.
        exit /b 1
    )
)
if not exist "%RV350_DISK%" (
    echo Missing disk: %RV350_DISK%
    exit /b 1
)
echo %RV350_SYSTEM% / %RV350_ACCEL% / RV350 AGP / Vulkan: %RV350_RENDERER%
echo Writable disk: %RV350_DISK% ^(%RV350_DISK_FORMAT%^)
echo PS/2 retained; relative USB mouse enabled. Monitor: Ctrl+Alt+2.
if /i "%~1"=="--check" exit /b 0
if not exist "%RV350_NVRAM%" (
    for %%F in ("%RV350_NVRAM%") do if not exist "%%~dpF" mkdir "%%~dpF"
    if exist "%~dp0nvram.bin" (
        copy /b "%~dp0nvram.bin" "%RV350_NVRAM%" >nul
    ) else (
        powershell -NoProfile -Command "$b=New-Object byte[] 262144; for($i=0;$i -lt $b.Length;$i++){$b[$i]=255}; $f=[IO.File]::Open($env:RV350_NVRAM,[IO.FileMode]::CreateNew); try{$f.Write($b,0,$b.Length)}finally{$f.Dispose()}"
    )
    if errorlevel 1 exit /b 1
)
"%~dp0runtime\qemu-system-x86_64.exe" ^
    -name "MoeRain C-KT600L - %RV350_SYSTEM% - RV350" ^
    -machine kt600,mc97=off,printer=off,x-via-fixed-irq-routing=on%RV350_COMPAT% ^
    -accel %RV350_ACCEL% -cpu %RV350_CPU% -m 1G -smp 1 -no-user-config ^
    -L "%~dp0runtime\pc-bios" ^
    -drive "if=pflash,format=raw,readonly=on,file=%~dp0runtime/bios.bin" ^
    -drive "if=pflash,format=raw,file=%RV350_NVRAM%" ^
    -drive "if=none,id=hda,format=%RV350_DISK_FORMAT%,file=%RV350_DISK%" ^
    -device ide-hd,drive=hda,bus=ide.0 ^
    -drive if=none,id=cdrom,media=cdrom ^
    -device ide-cd,drive=cdrom,bus=ide.1 ^
    -global kt600-host.agp=on ^
    -device kt600-agp-bridge,id=agp,addr=01.0 ^
    -device "rv350-vga,id=rv350,bus=agp,addr=00.0,agp=on,romfile=%RV350_VBIOS%,hw-cursor=on,vulkan=%RV350_RENDERER%" ^
    -usb -device usb-mouse,id=rv350-usb-mouse ^
    -netdev user,id=rv350-net -device "%RV350_NIC%,id=rv350-nic,netdev=rv350-net,bus=pci.0,addr=0b.0,romfile=" -audio sdl -rtc base=localtime ^
    -boot order=c -display sdl,gl=off -monitor vc -serial none -parallel none
exit /b %errorlevel%
