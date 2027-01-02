# MoeRain C-KT600L — QEMU `kt600` 主板机型

一个真实的 VIA **KT600 + VT8237** Socket A 主板模拟，用于在 QEMU 中运行
32 位 Linux 与 Windows XP / 2000。QEMU 机型名为 `kt600`，主板型号为
**MoeRain C-KT600L**。

> 这是一个**个人**兴趣项目，用于复古系统与驱动实验。
> **它不是 QEMU 官方的一部分，且绝不能提交到 QEMU 上游。**
> 详见 [NOTICE.md](NOTICE.md)。

---

## 状态

### RV350 通用包 / Longhorn 5219、Vista 与 Windows 7

[RV350 通用发行包](https://github.com/EastCation/qemu-kt600/releases/tag/RV350-Universal-20270102)
提供 TCG/WHPX + AGP RV350 + CPU/Vulkan 的 Windows x64 运行包、完整对应源码及组合补丁。
此前 [RV350-Release](https://github.com/EastCation/qemu-kt600/releases/tag/RV350-Release)
的 Vista 与 Win7 Aero 均已由用户确认正常。Win7 入口包含配套 VMware 接口
兼容设置。
用法、验证范围与限制见 [RV350 发行说明](docs/rv350-release.zh-CN.md)。

2027-01-02 通用包已加入 Longhorn 5219 TCG 入口、CPU/Vulkan 选择，以及
Chess Titans 的大批次绘制、DXT 块平铺与 ZMASK 深度清除修复。新启动器默认
直接读写自备 `hdd.vhd`，不自动创建备份或差分盘；仍可指定已有 qcow2。
旧版下载与通用包的区别、升级方法见 [运行说明](packaging/rv350/README-RV350.zh-CN.md)。
以下为本次 Longhorn 5219 TCG/AGP 实测，Vulkan 与 CPU 重绘均未再观察到
原渐变棋盘、棋子缺失及黑块；尚未覆盖完整对局或长期稳定性。

![RV350 在 Longhorn 5219 中以 Vulkan 运行 Chess Titans](docs/images/rv350-5219-chess-vulkan.png)

![同一 5219 客体临时切换 CPU 渲染后的 Chess Titans](docs/images/rv350-5219-chess-cpu.png)

### RV350 / Longhorn 4039 开发进展

2027-01-02：补上 PM4 寄存器 DMA 顶点程序上传，修正 X8 字形纹理的
16×2 微平铺解码。原驱动、TCG/AGP 配置下冷启动，侧边栏和任务栏文字恢复；
开启 DWM 后窗口标题及文字仍清晰，原全屏粉紫色块未重现。动画停顿尚未解决。
CPU/Vulkan 完整回归各 163 项通过、2 项环境跳过，KT600 8 项通过。
此处记录开发版验证，以上通用包的既有二进制尚未包含这两项修复。

![Longhorn 4039 开启 DWM 后的侧边栏、任务栏和窗口文字](docs/images/rv350-4039-dwm-text.png)

### 音乐 CD 数字播放与声卡修正

[v0.4.13-cdda-audio 实验预发布](https://github.com/EastCation/qemu-kt600/releases/tag/v0.4.13-cdda-audio)
提供更新后的 `runtime/qemu-system-x86_64.exe`、VIA AC97 / Intel HDA 两个启动入口、完整对应源码及组合补丁。
Windows 7 Lite 中 8 条音轨已校验，数字播放、暂停、恢复和切换曲目已实测。
拖动窗口卡顿、WMP 短暂静音和客户机时钟漂移仍待后续处理。
用法、验证范围和实验开关见 [CDDA 运行说明](packaging/cdda/README-CDDA.zh-CN.md)。

### PPPoE 模拟 ISP（可选补丁）

新增 [`patches/qemu-pppoe-isp.patch`](patches/qemu-pppoe-isp.patch)：
使用 `-net pppoe` 模拟 ISP，让虚拟机内的 PPPoE 宽带连接通过宿主机上网。
默认接受任意账号密码，也支持命令行或 INI 配置文件指定 PAP 凭据。
Windows 构建和 10 项协议/本机 TCP、UDP 转发测试已通过；尚未验证实际
Windows 客户机拨号。现有发行包不包含此功能，需要应用补丁后重新构建。
使用方法和限制见 [PPPoE 说明](docs/pppoe-isp.zh-CN.md)。

### 实验性移植 FX5600（NV31）

新增 [FX5600 实验预发布](https://github.com/EastCation/qemu-kt600/releases/tag/v0.4.11-fx5600-experimental)：
Windows x64 ZIP Pack、CPU / 宿主 Vulkan 渲染、对应源码快照与组合补丁。
实际 Longhorn 4074 Aero 已由用户确认鼠标正常、任务栏及侧边栏闪烁消失。
移植尚不完整；详见 [说明与运行方法](docs/fx5600-experimental-release.md)。

![实验性 FX5600 在 Longhorn 4074 中运行 Aero](docs/images/longhorn4074-fx5600.png)

### 原有平台验证

| 项目 | 状态 |
|------|------|
| Windows XP SP3 安装 + 启动 | ✅ 已验证（中文版，PATA 主盘） |
| Alpine Linux 6.6 32 位启动 | ✅ 已验证（串口登录） |
| ACPI（VIA PM / PIRQ） | ✅ 无 Error/Warning，link 10/10/11/11 |
| ACPI 电池（可选） | ✅ Windows XP SP3 和 Linux 可读取电量与充电状态 |
| PS/2 键盘 / 鼠标 | ✅ 已验证 |
| SATA（VT6420，`sata_via` / `viamraid`） | ✅ Linux 链路 up；Windows `viamraid` 驱动正常启动（BAR5 为 I/O 空间，单盘可用）；ReactOS 0.4.15 安装程序可进入 usetup |
| SiI3114 4 口 SATA（可选，BIOS 启动） | ✅ 四个口均可由卡上 option ROM 启动；Linux `sata_sil` 四盘原生模式已验证 |
| USB 2.0（3×UHCI + 1×EHCI） | ✅ 4 个总线，设备枚举正常 |
| AC'97 音频 | ✅ VIA WDM 驱动可安装、编解码器有实际寄存器活动（默认 `-audio sdl`） |
| CD-DA 音频 CD（CUE/BIN、MDS/MDF） | ✅ 数据轨道可读；Windows Me 中 WMP7 数字播放、暂停/继续/停止已实测 |
| 磁盘 / 光驱型号 | ✅ 默认报告真实 PATA/SATA/SCSI 型号与序列号，可用 `model=` 等覆盖 |
| 串口 ×2 / 并口 / 软驱 | ✅ 已验证 |
| 虚拟 ESC/P 打印机（默认 LPT1，输出 PDF） | ✅ 已验证 |
| 拨号调制解调器（`hayes-modem`，内置 Slirp） | ✅ Windows 2000 拨 `0` 成功；Linux `pppd` 已验证 |
| MPU-401 MIDI（`mpu401`，宿主 WinMM 输出） | ✅ 复位 / UART / running status / SysEx 已测，MIDI 消息已送达宿主设备 |
| 3dfx Voodoo3 PCI（可选） | ✅ XP 安装界面 / VGA 文本 / UEFI GOP 已实测 |
| 32 位 UEFI 固件（OVMF IA32 + MoeRain 开机画面 + Voodoo3 GOP） | ✅ UEFI Shell、Alpine 3.20 i686、Voodoo3 显示、S5 关机已验证；XP/2000 不支持 UEFI |
| 真实主板 BIOS 直接启动 | ❌ 不可用（见“已知限制”） |

## 硬件与设备树

- **CPU**：TCG 下默认 `athlon-xp`（*AMD Athlon(tm) XP 2500+ @ 1.83GHz*，Barton，Family 6 / Model 10，无 SSE2）；使用 `-accel whpx` 时默认 `host`，以暴露宿主 CPU 的 SSE2 等特性。显式 `-cpu athlon-xp` 可强制回真实型号。
- **北桥**：KT600 `1106:3189`（i440fx 子类近似，PAM 0x59）
- **南桥**：VT8237 ISA `1106:3227`
- **IDE**：VT82C586B `1106:0571`（`pata_via`，两个通道）
- **SATA**：VT6420 `1106:3149`（`sata_via`）
- **SATA（可选）**：Silicon Image SiI3114 `1095:3114`（4 口，总线
  `sata2.0`–`sata2.3`；BIOS 启动需用 `romfile=` 提供卡的 option ROM）
- **硬盘**：PATA 默认 `ST380011A`，SATA 默认 `WDC WD5000AAKX-00ERMA0`；
  均可用 `model=` / `serial=` / `ver=` 覆盖
- **USB**：3× UHCI `1106:3038` + 1× EHCI `1106:3104`（EHCI 6 端口，UHCI 为其 companion）
- **音频**：VT8237 AC'97 `1106:3059` + MC'97 `1106:3068`
- **光驱**：IDE 从盘（`ide.1`），默认报告 `BENQ DVDROM DD185G`（固件 `GB33`），支持数据 CD、CUE/BIN 与 MDS/MDF 音频 CD
- **网卡**：Realtek RTL8139（默认）
- **调制解调器**：可选 Hayes 兼容 `hayes-modem`，接在 COM1–COM4 之一（默认 COM2），
  内置 AT 命令 + PPP + 独立 Slirp（`10.0.3.0/24`）
- **MIDI**：可选 Roland MPU-401（`mpu401`，UART 模式，I/O `0x330/0x331`、
  IRQ 5），MIDI 字节流转发到宿主机 WinMM 输出设备
- **超级 I/O**：2× 串口、1× 并口、1× 软驱、PS/2 键鼠
- **打印机**：虚拟 ESC/P 点阵打印机（默认启用，`-M kt600,printer=off`
  关闭），挂载到默认 LPT1；文本、常用 ESC/P 命令与光栅图形渲染后经
  zlib 压缩，写入 `./output/printer-<时间戳>.pdf`

PIRQ[A-D] 默认路由为 `10:10:11:11`，使用外部 8259 + IOAPIC（`has-pic=false`）。

### 硬件加速（WHPX）

默认使用 TCG（纯软件），CPU 为 Athlon XP 2500+。Windows 上可加
`-accel whpx` 使用 WHPX；此时 `kt600` 的默认 CPU 自动切换为 `host`，
向 guest 暴露宿主 CPU 的 SSE2 等指令集，避免 Windows 图形驱动退回慢速
路径。若仍需模拟 Athlon XP，显式加 `-cpu athlon-xp` 即可覆盖：

```bash
qemu-system-x86_64 -M kt600 -accel whpx -cpu athlon-xp ...
```

### 显示后端（SDL / GTK）

本 fork 同时编入 **SDL** 与 **GTK** 两种显示后端，在没有 `-display`
时默认选择 **SDL**（上游默认优先 GTK）。可以显式切换：

```bash
qemu-system-x86_64 -M kt600 -display gtk ...
qemu-system-x86_64 -M kt600 -display sdl ...
```

- SDL 后端由 QEMU 定时器驱动：空闲 30 ms（约 33 fps），有输入事件时
  10 ms。
- GTK 后端按显示器刷新率设置定时器（60 Hz 约 16 ms，即 60 fps），
  适合视频和 3D 游戏。
- Windows 显示属性里看到的是 Voodoo3 模式的场频（60/70 Hz），并非
  窗口实际呈现帧率；若在 SDL 下觉得画面不流畅，可换 `-display gtk`。

Windows 构建若要包含 GTK，需要 MSYS2 的 `mingw-w64-x86_64-gtk3`
（`pacman -S mingw-w64-x86_64-gtk3`）；未安装时 configure 会自动
跳过 GTK，只保留 SDL。

## 构建

### 1. QEMU

需要基于 **QEMU v11.2.0-rc3**（commit `f210851c08`）。

```bash
git clone https://github.com/qemu/qemu
cd qemu
git checkout f210851c08
git apply /path/to/patches/qemu-kt600.patch
# 可选：3dfx Voodoo3 / Banshee PCI 显卡（GPL-2.0-or-later，移植自 86Box）
git apply /path/to/patches/qemu-voodoo3.patch
# 可选：PPPoE 模拟 ISP（需要 libslirp）
git apply /path/to/patches/qemu-pppoe-isp.patch

mkdir build && cd build
../configure --target-list=x86_64-softmmu --disable-docs --disable-werror
ninja
```

Windows 上推荐 MSYS2（`MINGW64`），并使用 `x86_64-elf` 交叉工具链构建固件。

### 2. 固件（SeaAwardBIOS）

使用 [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS)：

```bash
git clone https://github.com/EastCation/SeaAwardBIOS
cd SeaAwardBIOS
git apply /path/to/patches/seaawardbios-kt600.patch

make -j16 OUT=out/ CROSS_PREFIX=x86_64-elf- HOSTCC=gcc PYTHON=python3
# 产物：out/bios.bin（262144 字节）
```

补丁为固件加入 VIA KT600 识别，使其对 `1106:3189` 使用 i440fx PAM 影子路径。

> 本仓库 `bios/bios.bin` 是已构建好的固件，可直接使用。

### 3. 32 位 UEFI 固件（OVMF IA32）

基于 [EastCation/moerain-ovmf](https://github.com/EastCation/moerain-ovmf)
（edk2 分支 `moerain`，commit `55b2bd600e`）。`patches/edk2-kt600-ia32.patch`
恢复 OVMF IA32 平台并加入 MoeRain 开机画面与 VIA 支持：

```bash
git clone https://github.com/EastCation/moerain-ovmf
cd moerain-ovmf
git checkout 55b2bd600e
git apply /path/to/patches/edk2-kt600-ia32.patch

# 先按 edk2 文档准备 BaseTools（Python、NASM、IASL、MSVC 或 GCC）
# Windows（本构建使用 VS2026，MSVC 14.51）：
build -a IA32 -t VS2026 -b RELEASE -p OvmfPkg/OvmfPkgIa32.dsc -D FD_SIZE_4MB
# Linux：
build -a IA32 -t GCC -b RELEASE -p OvmfPkg/OvmfPkgIa32.dsc -D FD_SIZE_4MB
# 产物：Build/OvmfIa32/RELEASE_VS2026/FV/OVMF.fd
```

补丁内容：
- 恢复 `OvmfPkgIa32.dsc` / `.fdf` 及 IA32 相关源文件（上游已移除 IA32 OVMF）。
- 加入 `MoeRainPkg/BootSplashDxe`（Award/AMI 风格 POST 画面、CPU/内存/IDE/PCI 信息）。
- 加入 `MoeRainPkg/Voodoo3GopDxe`：3dfx Voodoo3/Banshee 的原生 UEFI GOP
  驱动（直接设置 32bpp 桌面模式，不依赖 VGA BIOS），在 `OvmfPkgIa32.dsc`
  和 `.fdf` 中注册。
- OVMF 识别 KT600 `1106:3189`：VIA PM base `0x4000`、ACPI 定时器、复位/关机、
  VT8237 PIRQ 路由。
- 修复 IA32 `CpuMp.c` 中 `AllocatePages` 的 8 字节写越界（栈上返回地址被清零）。
- IA32 DxeIpl 在无 NX 的 CPU（Athlon XP）上仍建立 PAE 页表，使 CpuDxe 的
  EFI memory attribute 协议可用。

> 本仓库发布包内的 `OVMF-IA32.fd` 是已构建好的 4 MB 固件。

## 运行

启动已安装的 Windows XP：

```bash
qemu-system-x86_64 \
  -M kt600 -bios bios.bin -m 512 \
  -drive if=none,id=hda,format=qcow2,file=winxp.qcow2 \
  -device ide-hd,drive=hda,bus=ide.0 \
  -vga std
```

从 ISO 安装 / 启动 Linux：

```bash
qemu-system-x86_64 \
  -M kt600 -bios bios.bin -m 512 \
  -cdrom install.iso \
  -drive if=none,id=sata0,format=raw,file=sata.img \
  -device ide-hd,drive=sata0,bus=sata.0
```

### 磁盘与光驱的默认型号

不指定 `model=` / `serial=` / `ver=` 时，`kt600` 会按真实硬件报告型号，
方便老系统与驱动识别：

| 位置 | model | 固件版本 | 序列号 |
|------|-------|----------|--------|
| PATA（`ide.0` / `ide.1`） | `ST380011A` | `3.06` | `5JVxxxxx` |
| SATA（`sata.*`、`sata2.*`、AHCI） | `WDC WD5000AAKX-00ERMA0` | `01.01A01` | `WD-WCC2Exxxxxxx` |
| 光驱（`ide-cd`） | `BENQ DVDROM DD185G` | `GB33` | `BENQxxxxxxxx` |

- ATAPI INQUIRY 按真实光驱拆成 vendor `BENQ` + product `DVDROM DD185G`，
  不再固定返回 `QEMU`。
- SCSI：`scsi-hd` 默认 `SEAGATE` / `ST336607LC`（固件 `0003`），
  `scsi-cd` 默认 `BENQ` / `DVDROM DD185G`。
- 显式指定仍然优先，例如：

```bash
-device ide-cd,drive=cd0,model="HL-DT-ST DVD-ROM GT30N",ver=1.00
-device ide-hd,drive=hda,model="WDC WD400BB-00JHC0",serial="WMAM9xxxxxxx"
```

> 升级后已完成安装的 Windows 可能把磁盘或光驱重新识别一次，属正常现象。

### ACPI 电池（可选）

在 `kt600` 的启动参数中加上：

```bash
-device battery,charge=85,charging=on
```

客体会识别到标准 ACPI 电池（`PNP0C0A`）。Windows XP 可在「控制面板 →
电源选项 → 电表」查看，Linux 可读取 `/sys/class/power_supply/BAT0/`。

在 QEMU 监控台（HMP，例如启动时加 `-monitor stdio`）中可随时修改：

```text
change battery on
change battery off
change battery 75
```

`on` 开始充电，`off` 停止充电（低于 100% 时显示为放电），`75` 将剩余电量设为 75%。
命令会通过 ACPI 通知客体。电量由监控台手动设定，不会随时间自动变化。
默认值为 `charge=100`、`charging=off`、`present=on`、`iobase=0xb00`。
`present=off` 表示电池槽为空；修改 `iobase` 时需选择空闲的 I/O 端口范围。

### Silicon Image SiI3114（可选，BIOS 启动 SATA 盘）

`kt600` 还内建一颗 Silicon Image SiI3114（PCI `1095:3114`）4 口 SATA
控制器，四个口分别对应总线 `sata2.0`–`sata2.3`，与主板自带的 VT6420
相互独立。用卡上的 option ROM 可以让 BIOS 从这些磁盘启动：

```bash
qemu-system-x86_64 \
  -M kt600 -bios bios.bin -m 512 \
  -device sii3114,id=sata2,romfile=/path/to/b5500.bin \
  -drive if=none,id=s0,format=raw,file=disk0.img \
  -device ide-hd,drive=s0,bus=sata2.0 \
  -drive if=none,id=s2,format=raw,file=disk2.img \
  -device ide-hd,drive=s2,bus=sata2.2 \
  -boot order=c
```

- **ROM 不随仓库/发行包提供**：请在 `romfile=` 中指定自备的 SiI3114
  BIOS。已验证的是 Silicon Image SiI3114 BIOS **5.5.00**
  （`b5500.bin`，131072 字节）；该文件版权归 Silicon Image。
- BIOS / option ROM 使用合并模式把四个口呈现为两个 IDE 通道：口 0/2
  是通道 0 的主/从，口 1/3 是通道 1 的主/从，由 device/head 的 DEV
  位选择；只接一个盘时任意口都可启动。Linux `sata_sil` 等原生驱动
  使用 0x80/0xC0/0x280/0x2C0 四个独立 taskfile，无需特殊设置。
- 已验证 SeaAwardBIOS 经卡上 ROM 的 Int13 从 `sata2.0`–`sata2.3`
  分别启动（四个口各测一次）；Alpine Linux 6.6 下 `sata_sil` 能同时
  识别四个口并正常 DMA 读取。
- Windows XP / 2000 从该卡启动时，安装阶段需要按 F6 提供 SiI3114
  驱动（Windows 不自带，本包不附带）。

### 32 位 UEFI 启动

用 `OVMF-IA32.fd` 替换 `-bios` 即可走 UEFI 路线（目标系统需自带 32 位
`BOOTIA32.EFI`）：

```bash
qemu-system-x86_64 \
  -M kt600 -bios OVMF-IA32.fd -m 512 -vga std \
  -cdrom alpine-x86.iso
```

若使用 Voodoo3，把 `-vga std` 换成 `-vga none -device voodoo3-vga`：

```bash
qemu-system-x86_64 \
  -M kt600 -bios OVMF-IA32.fd -m 512 \
  -vga none -device voodoo3-vga \
  -cdrom alpine-x86.iso
```

- 固件启动时显示 MoeRain 的 Award/AMI 风格 POST 画面；ESC 可进入
  UEFI Boot Manager，无启动设备时会停在 Boot Manager / UEFI Shell。
- 固件内置 `MoeRainPkg/Voodoo3GopDxe`，UEFI 下无需 Voodoo3 的 VGA BIOS
  （`3k12sd.rom`）；支持 640×480、800×600、1024×768、1280×1024、
  1600×1200（32bpp）。
- 仅支持 32 位 UEFI 系统。Windows XP / 2000 没有 UEFI 启动能力，请继续
  使用 `bios.bin`。
- 已验证 Alpine Linux 3.20 i686 启动到登录提示符（`-vga std` 与
  `voodoo3-vga` 两条路径）；UEFI Shell 下 `reset -s` 可经 VT8237 PM
  正常关机。

### 音频（AC'97 + SDL）

VT8237 的 AC'97 控制器（`1106:3059`，subsystem `1106:4552`，VT1612A codec）
在 Windows 里用 VIA 的 WDM 驱动（`VIAUDIO.INF`，在 `drivers.iso` 内）：

```bash
qemu-system-x86_64 -M kt600 -bios bios.bin -m 512 -audio sdl \
  -drive if=none,id=hda,format=qcow2,file=winxp.qcow2 \
  -device ide-hd,drive=hda,bus=ide.0 -boot order=c
```

`-audio sdl` 使用宿主 SDL 音频后端；也可换成 `-audio dsound` 或
`-audio wav,path=out.wav` 便于抓取输出。装完驱动后设备管理器中的
“多媒体音频控制器”即消失，系统声音可正常播放。

VT8237 的 MC'97 调制解调器 codec（功能 6，`1106:3068`）只是一个
占位设备：Windows 没有对应驱动，Linux `via82xx_modem` 也要求完整的
codec 模拟，所以两边都用不起来。若不想在设备管理器里看到它，可以
关掉：

```bash
qemu-system-x86_64 -M kt600,mc97=off ...
```

默认仍为 `mc97=on`，与原板一致；`-M kt600,help` 可查看该选项。

### CD 音频（音频 CD）

本 fork 新增了 `cdda` 块格式驱动，可以直接挂载音频 CD 镜像：

- **CUE/BIN**：支持 `AUDIO`、`MODE1/2048`、`MODE1/2352`、
  `MODE2/2336`、`MODE2/2352`，以及同一 BIN 内的**混合模式**
  （数据轨 + 音频轨）。
- **Alcohol 120% MDS/MDF**：读取 MDS 中的会话/轨道表与 MDF 原始扇区。

描述文件可以被自动识别，因此直接当光驱用即可：

```bash
qemu-system-x86_64 -M kt600 -bios bios.bin -m 512 -audio sdl \
  -cdrom /path/to/music.cue ...
```

或者显式指定格式与后端：

```bash
qemu-system-x86_64 -M kt600 -bios bios.bin -m 512 -audio sdl \
  -drive if=none,id=cd0,format=cdda,file=/path/to/music.mds \
  -device ide-cd,drive=cd0,bus=ide.1,audiodev=cd \
  -audiodev sdl,id=cd ...
```

要点：

- **数字播放**：Windows Me 的 Windows Media Player 7 会用 ATAPI
  `READ CD (0xBE)` 以 2352 字节原始扇区读取音频，再交给 guest 的
  AC'97 输出。也就是说，音量/静音由 guest 的混音器控制，与真实光驱
  的数字输出一致。
- **模拟播放**：`PLAY AUDIO` 系列命令与 `PAUSE/RESUME`、`STOP` 也已
  实现。这条路径的声音直接由宿主机后端播放，用 `ide-cd` 的
  `audiodev=` 选择后端（不写时使用 `-audio` 的默认后端），不经过
  guest 的 AC'97 混音器。
- 已实现 `READ TOC` 的格式 0/1/2（含 A0/A1/A2 与 lead-out）、
  `READ DISC INFORMATION`、`READ SUBCHANNEL`（格式 0/1/2）、
  `READ CD`、`SEEK` 等命令；TOC 时间、轨道控制位（数据/音频）、
  暂停与播放状态均按 MMC 规范返回。
- 块层保留 2048 字节逻辑视图供数据轨读取和启动；ATAPI `READ(10/12)`
  遇到音频轨或跨入音频轨时返回轨道模式错误。音频内容应通过 `READ CD` 读取。
- 预间隙：CUE 中 `INDEX 00` 的数据在 BIN 内时可直接读出；MDS 的
  pregap 不在 MDF 内，按规范以静音扇区补齐。
- 可用 `qemu-img info -f cdda disc.cue` 检查解析出的总扇区数：

  ```bash
  qemu-img info -f cdda music.cue
  # file format: cdda
  # virtual size: ...
  ```

- 已验证：Windows Me + WMP7 能读出 8 轨音频 CD 的完整 TOC 并播放；
  暂停/继续/停止、轨道跳转正常。合成的 CUE/MDS 测试盘（440 Hz /
  880 Hz 正弦）在 guest 内录到的 PCM 频率与镜像内容一致，确认
  MDS/MDF 偏移与 CUE 混合模式偏移都正确。

### MPU-401 MIDI（可选）

`kt600` 带一个 Roland MPU-401（UART 模式）ISA 设备，但默认不实例化，
需要时用 `-device mpu401` 加上。端口 `0x330/0x331`，默认 IRQ 5（IRQ 9
在这台机型上被 ACPI SCI 占用）。guest 写入数据端口的 MIDI 字节流
（支持 running status、SysEx、realtime 消息）会转发到宿主机 MIDI 输出：

```bash
qemu-system-x86_64 -M kt600 -bios bios.bin -m 512 \
  -device mpu401,output=3 ...
```

- `output` 是宿主机 WinMM MIDI 输出编号。省略时，QEMU 在启动时
  （POST 之前）于控制台列出本机设备并等待输入：

  ```
  ======Please choose a mpu401 output=====
  [0] MoeRain AWE64 Platinum FM Synth
  [1] MoeRain AWE64 Platinum Synth
  ...
  [3] Microsoft GS Wavetable Synth
  ...
  ========================================
  enter a number:
  ```

  若 stdin 不是控制台（自动化或无控制台启动），会自动选择 0；也可设
  `QEMU_MPU401_PROMPT=1` 强制显示选择列表。
- 其它属性：`iobase=0x330`（默认）、`irq=5`（默认）；`-device mpu401,help`
  可查看全部属性。
- 仅实现 MIDI 输出（host → 音源），没有 MIDI IN，也没有完整的智能模式
  命令集。Windows 2000/XP 需安装“MPU-401 Compatible MIDI Device”
  （I/O `0x330`、IRQ 5）；Linux 用 `snd-mpu401`。
- **客户机计时（v0.4.6 修复）**：Windows 9x/Me 打开 MIDI 后会把定时器
  切到 1 kHz；本机型会把每个 PIT 中断完整送达客户机，MIDI 播放速度与
  真实时间一致（此前可能只有约一半速度，音高正常）。

### 拨号调制解调器（`hayes-modem`）

`kt600` 附带一个 Hayes 兼容的内置调制解调器：它是标准 16550 串口 +
AT 命令 + PPP（LCP/IPCP）实现，每个实例自带一份独立 Slirp，拨通后
即可直接访问网络（含 DNS）。运行时脚本默认已启用：

```bash
qemu-system-x86_64 -M kt600 -bios bios.bin -m 512 \
  -serial null -device hayes-modem,attach=COM2
```

- `attach=COM1..COM4` 选择串口（默认 **COM2**）；`-serial null` 只是
  占住 COM1，避免它被当成串口控制台。
- 拨号：电话号码填 `0`（或 `0.0.0.0`）即可。`ATDT0` 会立即 `CONNECT`
  并进入 PPP 数据模式；这些 `0` 只是占位号码，不做真实呼叫。
- Windows 2000/XP：在“电话和调制解调器选项 → 调制解调器 → 添加”中
  选择“标准 33600 bps 调制解调器”，端口选 **COM2**；然后新建拨号连接，
  号码填 `0` 即可。连接成功后 `ipconfig` 会看到 PPP 适配器
  `10.0.3.15`，网关 `10.0.3.2`，DNS `10.0.3.3`。
- Linux：用 `pppd` 在该串口上执行 `ATDT0` 初始化即可，会得到
  `10.0.3.15 / 10.0.3.2`（已用 Alpine + pppd 2.5 验证）。
- 调试：给设备加 `debug=true`，AT 命令和 LCP/IPCP 协商会打印到 stderr。

### 虚拟打印机（默认启用）

`-M kt600` 默认在 LPT1 挂一台虚拟 ESC/P 点阵打印机，用
`-M kt600,printer=off` 可关闭。guest 写入 LPT1 的打印数据会在
QEMU 当前目录生成 `./output/printer-<时间戳>.pdf`：文本按点阵
字体渲染，支持 CR/LF/FF/TAB、常用 ESC/P 命令和光栅图形，每页经
zlib 压缩写成标准 PDF；空闲或退出时自动写盘。只有使用默认 LPT1
后端时才挂载，显式指定 `-parallel` 时不接管。

### 3dfx Voodoo3（可选）

`patches/qemu-voodoo3.patch` 加入 `voodoo3` 与 `voodoo3-vga` 两个 PCI 设备
（移植自 [QEmu-3Dfx-Voodoo-3-Port](https://github.com/Falke3434/QEmu-3Dfx-Voodoo-3-Port)，
原始实现来自 86Box，GPL-2.0-or-later）。`voodoo3-vga` 默认启用 legacy VGA，
可直接作为唯一主显卡使用，无需 `-vga`：

```bash
qemu-system-x86_64 -M kt600 -bios bios.bin -m 512 \
  -device voodoo3-vga,romfile=/path/to/3k12sd.rom \
  -drive if=none,id=hda,format=qcow2,file=winxp.qcow2 \
  -device ide-hd,drive=hda,bus=ide.0 -boot order=c
```

- ROM **不随仓库/发行包提供**，请自备 Voodoo3 BIOS（例如 V3 3000 的
  `3k12sd.rom`，64 KB）。
- 默认 `model=3`（V3 3000）；V3 2000 的 BIOS 用 `model=2`。
- XP/2000 安装阶段的 VGA/VESA 文本界面可用；装完系统后需自行安装 3dfx 驱动。
- 普通 `voodoo3` 设备是纯 3D 加速卡（`legacy-vga` 默认关闭），可作为第二块卡。

## 已知限制 / 近似项

本项目追求“行为真实”，但以下部分为近似实现，并非逐寄存器复刻：

- **北桥**：KT600 用 i440fx 子类实现（PCI ID 为 `1106:3189`），影子寄存器沿用
  i440fx 的 PAM（0x59），而非真实的 VIA 北桥寄存器。
- **电源管理**：复用 VT82C686B 的 VIA PM，而非 VT8237 的完整实现。
- **SATA（VT6420）**：采用 VT6420 寄存器布局（BAR5 为 256 字节 I/O 窗口，两个 SATA
  端口各占 128 字节），以便 `sata_via` 的 vt6420 驱动与 Windows `viamraid`
  驱动绑定。Windows 驱动用 `IN`/`OUT` 访问 SStatus/SControl，因此 BAR5 必须
  声明为 I/O 空间；若声明为 MMIO，`IN` 会读到 `0xff`（DET=0xf），驱动会
  误判每个通道都有设备并最终以 Code 10 失败。两个 SATA 通道共享一条 PCI
  INTx，机型复位时随 PIRQ 路由把 IRQ 10/11 设为电平触发（8259 ELCR），
  与真实 BIOS 的行为一致。
- **SATA（SiI3114）**：寄存器布局按 Linux `sata_sil` 的 `sil_port[]`
  实现；BIOS 合并模式按 device/head 的 DEV 位把 0x80/0xC0 映射到
  口 0/1 或 2/3。SStatus 在接盘时固定返回 0x113，未做真实的链路
  训练/错误注入。option ROM 与 Windows 驱动均需自备。
- **USB**：EHCI/UHCI companion 拓扑按 VT8237 组织，但控制器模型来自通用 EHCI/UHCI。
- **MPU-401**：实现 UART 模式与 MIDI 输出，智能模式只处理常用的复位、
  UART 切换和版本查询；没有 MIDI IN，也没有宿主 MIDI 输入的转发。
- **UEFI 固件**：OVMF IA32 的 VIA 适配只覆盖 PM 定时器、复位/关机、PIRQ
  路由与 KT600 识别；其余仍按 i440fx/q35 平台逻辑运行。固件为 32 位，
  不能启动 x64 UEFI 系统。

### 关于真实 BIOS（`Hkt600lv140.bin`）

真实的 H-KT600L BIOS 是**压缩的 Award 6.00 镜像**：

| 偏移 | 内容 |
|------|------|
| `0x00016` | 主板标识 `HKT600L.V14`（压缩流中的字面量） |
| `0x37400` | `= Award Decompression Bios =`（解压器） |
| `0x3E000` | `Award BootBlock BIOS v1.0`（8 KB 引导块） |
| `0x3FFE8` | Award BIOS ID `6A6LY00GC` |
| 压缩模块 | `ACPITBL.BIN`、`awardext.rom`、`awardeyt.rom`、`AwardBmp.bmp` |

该镜像**无法在 QEMU 中直接启动**：其引导块需要解压主镜像到真实的 KT600 北桥
影子 RAM 并校验，而本机型使用 i440fx 近似的 PAM，引导块写入的是真实 VIA 北桥
寄存器，影子 RAM 不会被正确启用，因此停在 `BIOS ROM checksum error`。这不是单纯
的校验和字节问题（已测试文件末尾、`0x1FFFF`、`0x2FFFF` 均无效）。

因此本机型使用 **SeaAwardBIOS** 作为固件，真实 BIOS 仅作为参考
（板名、Award ID、ACPI 表所在模块）。

## 致谢

- [QEMU](https://www.qemu.org/)
- [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS)
- [QEmu-3Dfx-Voodoo-3-Port](https://github.com/Falke3434/QEmu-3Dfx-Voodoo-3-Port)（Voodoo3 设备，GPL-2.0-or-later）
- [86Box](https://github.com/86Box/86Box)（Voodoo3/Banshee 原始设备模型）
- [The Retro Web — Top Star H-KT600L](https://theretroweb.com/motherboards/s/top-star-h-kt600l)

## 许可证

QEMU 补丁遵循 **GPL-2.0-or-later**（与 QEMU 一致）。SeaAwardBIOS 补丁遵循其
上游许可证。详见 [NOTICE.md](NOTICE.md)。
