MoeRain C-KT600L — RV350 通用包（2027-01-02）
==========================================

- 提供 Longhorn 5219 TCG、Vista/Win7 WHPX 入口；可选择 CPU/Vulkan 渲染。
- 默认直接读写自备磁盘，不自动创建备份或差分盘；已有 qcow2 可显式指定。
- 修复超过 8192 项的合法绘制被丢弃、DXT1/3/5 块平铺和 mip 过渡、ZMASK 深度清除。
- Longhorn 5219 棋盘、双方棋子及重绘画面已观察正常，CPU/Vulkan 各 160 项回归通过、2 项跳过。
- [截图与验证范围](docs/rv350-release.zh-CN.md)；CPU 为同次运行临时切换验证，非独立冷启动。
- 通用包、完整对应源码、基线组合补丁、校验及许可证一并提供；原 RV350-Release 历史记录保留。

MoeRain C-KT600L — RV350-Release
===============================

- WHPX + AGP RV350 + Vulkan；Vista 与 Win7 Aero 已分别由用户验收。
- 修复宏平铺地址、PVS 并行标量与 SDL 光标定位；加入 DXT/Cube/mip/各向异性及 16 位目标支持。
- 补齐 WHPX MMIO PUSH，修复 Win7 `0xFC`；Win7 入口配套关闭 VMware 端口和频率接口声明，排除已复现的 `0x8E` 路径。
- Windows x64 运行包、完整对应源码、基线组合补丁、验证记录、许可证及 SHA256。
- 两套入口使用持久差分盘，保留原 VHD；保留 PS/2、增加 USB 相对鼠标与交互 Monitor。
- 部分图形路径仍由 CPU 执行，未宣称全 Vulkan 或全部游戏兼容。详见 [发行说明](docs/rv350-release.zh-CN.md)。

MoeRain C-KT600L × QEMU `kt600` v0.4.13-cdda-audio
================================================

- 完善 Windows 7 数字 CD 音频读取：`READ CD 0xf0`、`READ CD MSF`、跨轨读取、能力声明与介质事件。
- 修正 VIA AC97 旧式 SGD / DXS 格式、DMA 表交接、缓冲、DAC 时钟及延迟 ISR 续交。
- Intel HDA 满缓冲时保留样本，限制延迟后的 DMA 追赶；提供禁用 AC97 的 HDA 启动入口。
- 包含 NV31 可选 Vulkan 绘制线程、索引合批及 SDL 欠载跟踪；绘制线程和 Windows 高精度等待默认关闭。
- 75 项回归通过：IDE/CDDA 21、AC97 5、HDA 4、NV31 软件 22、NV31 Vulkan 线程 22、AHCI 换盘 1。
- 独立 Windows x64 runtime、启动脚本、对应完整源码、基于 `f210851c08` 的组合补丁及 SHA256 校验值。
- 完整快照保留现有 RV350、共享 Vulkan 和打印机实验修改，本次未重新完整验收这些设备。PPPoE 仍为独立可选补丁，未编入本包。
- 拖动客户机窗口的卡顿、WMP 短暂静音及客户机时钟漂移仍未解决；TCG 下的完整客户机播放对照尚未完成。

运行说明见 [CDDA 实验包](packaging/cdda/README-CDDA.zh-CN.md)。
个人 AI 辅助实验 Fork，不用于 QEMU 上游贡献；不附带客户机磁盘、音乐或系统镜像、驱动和专有显卡 ROM。

未发布：PPPoE 模拟 ISP 可选补丁
================================

- 新增 `patches/qemu-pppoe-isp.patch`，通过 `-net pppoe` 或
  `-netdev pppoe,id=isp` 提供单会话 IPv4 PPPoE 模拟 ISP。
- 默认接受任意 PAP 账号密码；可通过命令行或 INI 配置指定校验凭据。
- 支持 LCP/IPCP、IP 与 DNS 分配、重拨和 libslirp 网络转发。
- Windows 构建及 10 项协议/TCP/UDP 转发测试通过；实际 Windows
  客户机拨号尚未验证。仅提供源码补丁，现有发行包未更新。
- 使用方法、应用顺序及限制见 [PPPoE 说明](docs/pppoe-isp.zh-CN.md)。
- 含 AI 辅助生成的实验代码，不得作为 QEMU 上游贡献提交。

MoeRain C-KT600L × QEMU `kt600` v0.4.11-fx5600-experimental
=======================================================

实验性移植 FX5600（NV31），个人实验预发布：

- Windows x64 ZIP Pack，保留 stdio monitor，提供 CPU 和宿主 Vulkan 渲染。
- 实际 Longhorn 4074 Aero 中，用户确认鼠标正常、闪烁消失。
- 修正纹理矩阵、M2MF 翻页，以及 Vulkan HOST_CACHED 内存选择。
- NV31 qtest 在 CPU、RTX 4060 Laptop、Radeon 780M 上各 20/20。
- 提供与实际验收 EXE 对应的源码快照、基于 `f210851c08` 的完整组合补丁、校验值和运行截图。
- 固定功能光照、texgen、mipmap、完整裁剪、stencil 与部分命令仍未完成。

运行说明见 [FX5600 说明](docs/fx5600-experimental-release.md)。含 AI 辅助实验代码，
不是 QEMU 官方版本，不用于 QEMU 上游贡献；显卡 BIOS 与客户机系统不随包分发。

MoeRain C-KT600L × QEMU `kt600` v0.4.10
========================================

新增（v0.4.10）
---------------

- **新增虚拟 ESC/P 点阵打印机**（机器属性 `printer`，默认启用；
  `-M kt600,printer=off` 关闭）：
  - 挂载到默认并口 LPT1；guest 写入 LPT1 的打印数据会在 QEMU 当前
    目录生成 `./output/printer-<时间戳>.pdf`。
  - 文本按点阵字体渲染，支持 CR/LF/FF/TAB、常用 ESC/P 命令与光栅
    图形；每页经 zlib 压缩后写成标准 PDF，空闲或退出时自动写盘。
  - 新增 `qemu_parallel_is_default()`：只有使用默认 LPT1 后端时才
    自动挂载，显式 `-parallel` 时不接管。
- `qemu-kt600.patch` 更新：新增 `hw/i386/kt600-printer.c/h`；修改
  `hw/i386/kt600.c`、`hw/i386/meson.build`（KT600 链接 zlib）、
  `include/system/system.h` 与 `system/vl.c`（仅并口辅助函数，与
  `qemu-voodoo3.patch` 对 `system/vl.c` 的改动互不冲突）。
- `kt600-runtime-win64.zip` 待重新构建上传，以包含打印机支持。
- `qemu-voodoo3.patch`、`seaawardbios-kt600.patch`、`bios.bin`、
  `edk2-kt600-ia32.patch`、`OVMF-IA32.fd` 与 v0.4.9 相同。

MoeRain C-KT600L × QEMU `kt600` v0.4.9
========================================

修复 / 更新（v0.4.9）
----------------------

- **新增可选 ACPI 电池**：用 `-device battery,charge=85,charging=on` 启动，
  客体会枚举到标准 ACPI 控制方法电池（`PNP0C0A`）。
- 在 QEMU 监控台可用 `change battery on` / `off` 切换充电，
  用 `change battery 75` 设置剩余电量。VIA PM 通过 GPE0 和 SCI 通知客体刷新状态。
- Windows XP SP3 与 Alpine Linux 3.20 已实测识别电池，并实时跟随监控台的电量与充电状态更新。
  `_BST` 显式读取寄存器，确保 XP 的内置电池驱动收到四个整数。
- 默认不挂载电池。升级后，已有客体系统可能因 FADT 中新增的 GPE0 描述重新枚举一次 ACPI 设备。

发行文件
--------

- `kt600-runtime-win64.zip`：Windows 便携运行包，更新了 QEMU 程序与说明。
- `qemu-kt600.patch`：适用于 QEMU **v11.2.0-rc3**（`f210851c08`）。
- `qemu-voodoo3.patch`、`seaawardbios-kt600.patch`、`bios.bin`、
  `edk2-kt600-ia32.patch`、`OVMF-IA32.fd` 与 v0.4.8 相同。
- `SHA256SUMS.txt`：发行文件的 SHA-256 校验值。

MoeRain C-KT600L × QEMU `kt600` v0.4.8
========================================

Reports real hardware identities for emulated IDE/SATA disks and CD-ROMs
instead of the generic QEMU names.

修复 / 更新（v0.4.8）
----------------------

- **磁盘与光驱默认报告真实硬件型号**，不再是 `QEMU HARDDISK` /
  `QEMU DVD-ROM`：
  - PATA 盘：`ST380011A`（Seagate 80 GB），固件 `3.06`，序列号
    `5JVxxxxx`。
  - SATA 盘（VT6420 `sata.*`、SiI3112/3114 `sata2.*`、AHCI）：
    `WDC WD5000AAKX-00ERMA0`，固件 `01.01A01`，序列号
    `WD-WCC2Exxxxxxx`。
  - 光驱（`ide-cd`）：`BENQ DVDROM DD185G`，固件 `GB33`，序列号
    `BENQxxxxxxxx`；ATAPI INQUIRY 现在把 model 拆成 vendor `BENQ`
    与 product `DVDROM DD185G`，不再固定返回 `QEMU` / `QEMU DVD-ROM`。
  - SCSI：`scsi-hd` 默认 `SEAGATE` / `ST336607LC`（固件 `0003`，
    序列号 `3KSxxxxx`），`scsi-cd` 默认 `BENQ` / `DVDROM DD185G`。
  - 新增 `IDEBus.is_sata`，由 VT6420、SiI3112、SiI3114 与 AHCI 置位，
    用于区分 PATA 与 SATA 的默认型号。
  - 显式 `model=` / `serial=` / `ver=`（SCSI 为 `vendor=` /
    `product=` / `ver=` / `serial=`）仍然优先于默认值。
- `qemu-kt600.patch` 更新：修改 `hw/ide/core.c`、`hw/ide/atapi.c`、
  `hw/ide/ahci.c`、`hw/ide/sii3112.c`、`hw/ide/sii3114.c`、
  `hw/ide/via.c`、`hw/scsi/scsi-disk.c`、`include/hw/ide/ide-bus.h`
  与 `tests/qtest/ide-test.c`；其余文件与 v0.4.7 相同。
- `kt600-runtime-win64.zip` 已更新（新的 QEMU 可执行文件与 README）。
- `OVMF-IA32.fd`、`edk2-kt600-ia32.patch`、`qemu-voodoo3.patch`、
  `seaawardbios-kt600.patch`、`bios.bin` 与 v0.4.7 相同。

Assets
------
- `qemu-kt600.patch` - apply to QEMU **v11.2.0-rc3** (`f210851c08`).
- `qemu-voodoo3.patch` - optional 3dfx Voodoo3/Banshee PCI device
  (ported from 86Box, GPL-2.0-or-later). Adds `voodoo3` and `voodoo3-vga`.
- `seaawardbios-kt600.patch` - apply to
  [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS).
- `edk2-kt600-ia32.patch` - apply to
  [EastCation/moerain-ovmf](https://github.com/EastCation/moerain-ovmf)
  (`moerain`, `55b2bd600e`) to build the 32-bit UEFI firmware.
- `bios.bin` - prebuilt SeaAwardBIOS firmware (262144 bytes).
- `OVMF-IA32.fd` - prebuilt 32-bit UEFI firmware (4 MB, with Voodoo3 GOP).
- `kt600-runtime-win64.zip` - portable Windows runtime (~ 79 MB).
- `SHA256SUMS.txt` - hashes of the assets above.

MoeRain C-KT600L × QEMU `kt600` v0.4.7
========================================

Adds CD-DA (audio CD) support: CUE/BIN and Alcohol MDS/MDF images can be
attached to the IDE CD-ROM and played from Windows.

修复 / 更新（v0.4.7）
----------------------

- **新增 CD-DA（音频 CD）支持**，可以直接把音频 CD 镜像挂到光驱：
  - 新的块格式驱动 `cdda`，支持 CUE/BIN（`AUDIO`、`MODE1/2048`、
    `MODE1/2352`、`MODE2/2336`、`MODE2/2352`，以及同一 BIN 内的
    混合模式）和 Alcohol 120% MDS/MDF。
  - 描述文件可自动识别，直接 `-cdrom music.cue` 或
    `-cdrom music.mds` 即可，无需手动指定 `format=cdda`。
  - 整张光盘仍以 2048 字节逻辑扇区呈现：数据轨道可正常读文件和
    启动；音频轨道与 pregap 在该视图中读出为 0。
  - 实现 ATAPI MMC 音频命令：`READ TOC`（格式 0/1/2，含 A0/A1/A2
    与 lead-out）、`READ DISC INFORMATION`、`READ SUBCHANNEL`
    （格式 0/1/2）、`READ CD (0xBE)`（含 2352 字节原始音频）、
    `SEEK`、`PLAY AUDIO`（10/MSF/TRACK-INDEX/12）、`PAUSE/RESUME`
    与 `STOP`。
  - **数字播放**：Windows Me 的 WMP7 使用 `READ CD` 读取 2352 字节
    原始音频，经 guest 的 AC'97 输出，音量/静音由 guest 混音器控制。
  - **模拟播放**：`PLAY AUDIO` 路径的声音由宿主音频后端直接播放，
    用 `ide-cd` 的 `audiodev=` 选择后端（省略时使用 `-audio` 的
    默认后端）。
  - 修复 CUE 混合模式镜像的字节偏移：同一个 BIN 里 MODE1/2048 数据
    轨与 2352 字节音频轨按各自扇区大小累加偏移；此前会把整个文件按
    单一扇区大小折算，导致后续轨道位置错误。
  - 已验证：Windows Me + WMP7 读出 8 轨音频 CD 的完整 TOC 并正常
    播放、暂停/继续/停止；合成的 CUE/MDS 测试盘在 guest 内录到的
    PCM 频率与镜像内容一致（440 Hz / 880 Hz），混合模式盘的 TOC、
    2048 字节数据读取与音频播放也都正常。
- `qemu-kt600.patch` 更新：新增 `block/cdda.c`、`include/block/cdda.h`、
  `hw/ide/cdda.c`，并修改 `hw/ide/atapi.c`、`hw/ide/core.c`、
  `hw/ide/ide-dev.c`、`hw/ide/ide-internal.h`、
  `include/hw/ide/ide-dev.h`、`block/meson.build`、
  `hw/ide/meson.build`、`tests/qtest/ide-test.c`；其余文件与 v0.4.6
  相同。
- `kt600-runtime-win64.zip` 已更新（新的 QEMU 可执行文件、README 及
  音频 CD 用法说明）。
- `OVMF-IA32.fd`、`edk2-kt600-ia32.patch`、`qemu-voodoo3.patch`、
  `seaawardbios-kt600.patch`、`bios.bin` 与 v0.4.6 相同。

Assets
------
- `qemu-kt600.patch` - apply to QEMU **v11.2.0-rc3** (`f210851c08`).
- `qemu-voodoo3.patch` - optional 3dfx Voodoo3/Banshee PCI device
  (ported from 86Box, GPL-2.0-or-later). Adds `voodoo3` and `voodoo3-vga`.
- `seaawardbios-kt600.patch` - apply to
  [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS).
- `edk2-kt600-ia32.patch` - apply to
  [EastCation/moerain-ovmf](https://github.com/EastCation/moerain-ovmf)
  (`moerain`, `55b2bd600e`) to build the 32-bit UEFI firmware.
- `bios.bin` - prebuilt SeaAwardBIOS firmware (262144 bytes).
- `OVMF-IA32.fd` - prebuilt 32-bit UEFI firmware (4 MB, with Voodoo3 GOP).
- `kt600-runtime-win64.zip` - portable Windows runtime (~ 83 MB).
- `SHA256SUMS.txt` - hashes of the assets above.

MoeRain C-KT600L × QEMU `kt600` v0.4.6
========================================

Fixes guest clock drift at 1 kHz that made MIDI playback run slow in
Windows 9x/Me.

修复 / 更新（v0.4.6）
----------------------

- **修复 1 kHz 定时器丢 tick 导致的客户机时钟变慢**，典型症状是
  Windows Me 里通过 MPU-401 播放 MIDI 时速度只有正常的一半左右，
  而音高正常。
  - 原因：Windows 9x/Me 打开 MIDI 后会驱动 VTD 定时器把 PIT 通道 0
    从 200 Hz 切到 1 kHz。QEMU 的 PIT 确实每秒产生约 1000 个 IRQ0
    上升沿，但宿主调度延迟会让多个脉冲在同一虚拟时刻成对到达；
    8259 的边沿触发只能保留一个尚未确认的边沿，重复边沿被丢弃，
    客户机每秒只确认约 720–850 次，于是 QPC / timeGetTime /
    GetTickCount 只有实时的 0.72–0.85 倍，按客户机时钟排程的 MIDI
    事件就整体变慢。
  - 修复：主 8259 在 IRQ0 边沿尚未被确认时，把新到的边沿记入待补
    计数；每次收到 EOI 后补发一个，直到把所有丢失的 tick 都还给
    客户机。仅作用于主片 IRQ0，不影响其它中断。
  - 验证：Windows Me 客户机内 1 kHz 阶段的 QPC 与宿主 TSC 比值由
    0.71–0.83 恢复到 1.000（TCG 与 WHPX 均已验证）；50 音符/10 ms、
    128 音符突发、稀疏音符等负载下均保持 1.000。
- `qemu-kt600.patch` 更新：新增 `hw/intc/i8259_common.c`、
  `include/hw/isa/i8259_internal.h` 的改动；其余文件与 v0.4.5 相同。
- `kt600-runtime-win64.zip` 已更新（新的 QEMU 可执行文件与 README）。
- `OVMF-IA32.fd`、`edk2-kt600-ia32.patch`、`qemu-voodoo3.patch`、
  `seaawardbios-kt600.patch`、`bios.bin` 与 v0.4.5 相同。

Assets
------
- `qemu-kt600.patch` - apply to QEMU **v11.2.0-rc3** (`f210851c08`).
- `qemu-voodoo3.patch` - optional 3dfx Voodoo3/Banshee PCI device
  (ported from 86Box, GPL-2.0-or-later). Adds `voodoo3` and `voodoo3-vga`.
- `seaawardbios-kt600.patch` - apply to
  [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS).
- `edk2-kt600-ia32.patch` - apply to
  [EastCation/moerain-ovmf](https://github.com/EastCation/moerain-ovmf)
  (`moerain`, `55b2bd600e`) to build the 32-bit UEFI firmware.
- `bios.bin` - prebuilt SeaAwardBIOS firmware (262144 bytes).
- `OVMF-IA32.fd` - prebuilt 32-bit UEFI firmware (4 MB, with Voodoo3 GOP).
- `kt600-runtime-win64.zip` - portable Windows runtime (~ 81 MB).
- `SHA256SUMS.txt` - hashes of the assets above.

MoeRain C-KT600L — QEMU `kt600` v0.4.5
========================================

Adds a Silicon Image SiI3114 4-port SATA controller. Disks attached to
it are bootable through the card's own option ROM.

新增（v0.4.5）
--------------

- **新增 Silicon Image SiI3114 4 口 SATA 控制器**（`-device sii3114`，
  PCI `1095:3114`）：
  - BAR5 为 0x400 字节 MMIO，BAR0–4 为 I/O 别名；四个 SATA 口对应
    总线 `sata2.0`–`sata2.3`，每口一个磁盘。
  - 实现四个独立 taskfile、BMDMA/BMDMA2、SStatus/SControl/SError、
    SIEN、传输模式、FIFO、confstat 和四路中断合并。
  - 兼容卡的 BIOS 合并模式：option ROM 把口 0/2 当作通道 0 的主/从，
    口 1/3 当作通道 1 的主/从，用 device/head 的 DEV 位选择；Linux
    `sata_sil` 等原生驱动仍使用 0x80/0xC0/0x280/0x2C0 四个独立
    taskfile。
  - BMDMA2 命令字节可写：Linux 驱动通过它启动 DMA。
  - **已验证**：SeaAwardBIOS 经 SiI3114 的 option ROM（5.5.00）从
    `sata2.0`–`sata2.3` 四个口分别启动（自写引导扇区输出
    `SII3114-BOOT-OK`）；空盘时报 “not a bootable disk”。
  - Linux Alpine 6.6 下 `sata_sil` 同时识别四个口，四盘 DMA 读取无
    超时/错误。
- option ROM 仍**不随包提供**（Silicon Image 版权 BIOS），使用
  `-device sii3114,romfile=...` 指定；Windows XP/2000 从该卡启动还需
  自备 SiI3114 驱动。
- `qemu-kt600.patch` 更新：新增 `hw/ide/sii3114.c`，并修改
  `hw/ide/Kconfig`、`hw/ide/meson.build`、`hw/i386/Kconfig`。
- `kt600-runtime-win64.zip` 更新 QEMU 可执行文件与 README。
- `OVMF-IA32.fd`、`edk2-kt600-ia32.patch`、`qemu-voodoo3.patch`、
  `seaawardbios-kt600.patch` 和 `bios.bin` 与 v0.4.4 相同。

Assets
------
- `qemu-kt600.patch` - apply to QEMU **v11.2.0-rc3** (`f210851c08`).
- `qemu-voodoo3.patch` - optional 3dfx Voodoo3/Banshee PCI device
  (ported from 86Box, GPL-2.0-or-later). Adds `voodoo3` and `voodoo3-vga`.
- `seaawardbios-kt600.patch` - apply to
  [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS).
- `edk2-kt600-ia32.patch` - apply to
  [EastCation/moerain-ovmf](https://github.com/EastCation/moerain-ovmf)
  (`moerain`, `55b2bd600e`) to build the 32-bit UEFI firmware.
- `bios.bin` - prebuilt SeaAwardBIOS firmware (262144 bytes).
- `OVMF-IA32.fd` - prebuilt 32-bit UEFI firmware (4 MB, with Voodoo3 GOP).
- `kt600-runtime-win64.zip` - portable Windows runtime (~ 81 MB).
- `SHA256SUMS.txt` - hashes of the assets above.

MoeRain C-KT600L — QEMU `kt600` v0.4.4
========================================

Follow-up snapshot. PCI interrupts are now level triggered, which fixes
SATA disks hanging the ReactOS 0.4.15 setup.

修复 / 变更（v0.4.4）
---------------------

- **修复 VT6420 SATA 导致系统启动卡死**：`kt600` 在复位时把 PIRQ 使用的
  IRQ 10/11 配置为电平触发（8259 ELCR），并把 VT6420 两个通道的中断
  合并到同一条 PCI INTx。
  - 根因：SeaAwardBIOS 与 ReactOS 都保持 PCI 中断为边沿触发；两个 SATA
    通道共享同一条 INTx，空闲通道读状态时会把线路拉低，使另一通道
    已挂起的中断边沿永久丢失。随后 CPU 停在 HAL 的 `sti; hlt` 空转。
  - 验证：同一个 64 MB 磁盘镜像接 `sata.0` 或 `sata.1` 都能通过
    `BOOT DRIVERS LOADED` 并进入 ReactOS usetup；不接 SATA 的配置
    保持不变。
- `qemu-kt600.patch` 更新（`hw/i386/kt600.c`、`hw/ide/via.c`、
  `hw/intc/i8259.c`、`include/hw/intc/i8259.h`）。
- `kt600-runtime-win64.zip` 更新 QEMU 可执行文件与 README。
- `OVMF-IA32.fd`、`edk2-kt600-ia32.patch`、`qemu-voodoo3.patch`、
  `seaawardbios-kt600.patch` 和 `bios.bin` 与 v0.4.3 相同。

Assets
------
- `qemu-kt600.patch` - apply to QEMU **v11.2.0-rc3** (`f210851c08`).
- `qemu-voodoo3.patch` - optional 3dfx Voodoo3/Banshee PCI device
  (ported from 86Box, GPL-2.0-or-later). Adds `voodoo3` and `voodoo3-vga`.
- `seaawardbios-kt600.patch` - apply to
  [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS).
- `edk2-kt600-ia32.patch` - apply to
  [EastCation/moerain-ovmf](https://github.com/EastCation/moerain-ovmf)
  (`moerain`, `55b2bd600e`) to build the 32-bit UEFI firmware.
- `bios.bin` - prebuilt SeaAwardBIOS firmware (262144 bytes).
- `OVMF-IA32.fd` - prebuilt 32-bit UEFI firmware (4 MB, with Voodoo3 GOP).
- `kt600-runtime-win64.zip` - portable Windows runtime (~ 81 MB).
- `SHA256SUMS.txt` - hashes of the assets above.

MoeRain C-KT600L — QEMU `kt600` v0.4.3
========================================

Follow-up snapshot. Legacy IRQ 5 is now reserved for the ISA MPU-401,
so Windows can no longer route the VT8237 USB controller onto it.

修复 / 变更（v0.4.3）
---------------------

- **修复 MPU-401 与 VIA USB 的 IRQ 5 冲突**：`kt600` 的 VT8237 PCI
  链接（LNKA–LNKD）在 ACPI `_PRS` 中不再提供 IRQ 5，只保留 `10` 和
  `11`。Windows 因此无法再通过 `_SRS` 把 USB（或其它 PCI 功能）路由
  到 IRQ 5，IRQ 5 由固定 IRQ 的 ISA MPU-401 独占。
  - 根因：`_PRS` 原先声明 `{5, 10, 11}`，而 `_SRS` 会接受 OS 写入的
    任意 IRQ；即使默认 PIRQ 路由为 `10:10:11:11`，Windows 仍可选择 5。
  - MPU-401 是 ISA 设备，无法与 PCI 设备共享中断，因此会报告资源冲突。
  - 生成后的 DSDT 已确认 `_PRS` 只含 `{10, 11}`，不含 IRQ 5。
  - 该改动只影响存在 VT8237 ISA 桥的 `kt600`；`pc` / `q35` 不受影响。
- `qemu-kt600.patch` 更新（`hw/i386/acpi-build.c`）。
- `kt600-runtime-win64.zip` 更新 QEMU 可执行文件。
- `OVMF-IA32.fd`、`edk2-kt600-ia32.patch`、`qemu-voodoo3.patch`、
  `seaawardbios-kt600.patch` 和 `bios.bin` 与 v0.4.2 相同。

Assets
------
- `qemu-kt600.patch` - apply to QEMU **v11.2.0-rc3** (`f210851c08`).
- `qemu-voodoo3.patch` - optional 3dfx Voodoo3/Banshee PCI device
  (ported from 86Box, GPL-2.0-or-later). Adds `voodoo3` and `voodoo3-vga`.
- `seaawardbios-kt600.patch` - apply to
  [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS).
- `edk2-kt600-ia32.patch` - apply to
  [EastCation/moerain-ovmf](https://github.com/EastCation/moerain-ovmf)
  (`moerain`, `55b2bd600e`) to build the 32-bit UEFI firmware.
- `bios.bin` - prebuilt SeaAwardBIOS firmware (262144 bytes).
- `OVMF-IA32.fd` - prebuilt 32-bit UEFI firmware (4 MB, with Voodoo3 GOP).
- `kt600-runtime-win64.zip` - portable Windows runtime (~ 81 MB).
- `SHA256SUMS.txt` - hashes of the assets above.

MoeRain C-KT600L — QEMU `kt600` v0.4.2
========================================

Follow-up snapshot. Both SDL and GTK display backends are now built in,
with SDL selected by default.

变更（v0.4.2）
--------------

- **同时编入 SDL 与 GTK 显示后端，默认改用 SDL**：没有 `-display` 时
  优先 SDL（上游优先 GTK）；`-display gtk` 仍可显式使用。
- **GTK 按显示器刷新率刷新**：60 Hz 屏幕上定时器约 16 ms/帧，即
  60 fps；SDL 空闲时仍为 30 ms（约 33 fps），有输入事件时 10 ms。
  这解释了“WHPX 下显示属性仍是 60/70 Hz、但画面只有约 31 fps”的
  现象——瓶颈在 UI 呈现定时器，不在 WHPX，也不在 Voodoo3 设备模型。
- `kt600-runtime-win64.zip` 新增 GTK3 运行库（`libgtk-3-0.dll`、
  `libgdk-3-0.dll`、Pango/Cairo/gdk-pixbuf 等）；QEMU 可执行文件更新。
- `qemu-kt600.patch` 更新：`ui/console.c` 调整默认显示后端顺序。
- 音频后端仍默认 SDL（`-audio sdl`），与显示后端无关。

MoeRain C-KT600L — QEMU `kt600` v0.4.1
========================================

Follow-up snapshot. With WHPX acceleration the machine now defaults to
the host CPU model, so the guest sees SSE2 and other host features.

修复 / 变更（v0.4.1）
---------------------

- **WHPX 下默认使用 host CPU**：`kt600` 的默认 CPU 改为动态选择：
  - TCG（默认）：仍是 `athlon-xp`（AMD Athlon XP 2500+ @ 1.83GHz）。
  - `-accel whpx` 或 `-M kt600,...,accel=whpx`：默认 `host`，向 guest
    暴露宿主 CPU 的 SSE2 等指令集，避免 Windows 图形驱动退回慢速路径
    （表现为刷新率偏低，即使显示属性仍报告 60/70 Hz）。
  - 显式 `-cpu athlon-xp` 仍可强制回真实型号。
- `qemu-kt600.patch` 更新；`kt600-runtime-win64.zip` 更新 QEMU 可执行
  文件与 README（新增 WHPX / 硬件加速说明）。

MoeRain C-KT600L — QEMU `kt600` v0.4.0
========================================

Fourth public snapshot. Adds a native UEFI GOP driver for the emulated
3dfx Voodoo3, so the 32-bit OVMF firmware can drive it directly instead
of relying on a legacy VGA BIOS.

新增（v0.4.0）
--------------

- **3dfx Voodoo3 UEFI GOP 驱动**：新增 `MoeRainPkg/Voodoo3GopDxe`：
  - 编入 `OVMF-IA32.fd`，匹配 PCI `121a:0005`（Voodoo3）和
    `121a:0003`（Banshee），在 PCI 句柄上安装
    `EFI_GRAPHICS_OUTPUT_PROTOCOL`。
  - 直接操作 Banshee/Voodoo3 原生寄存器设置 32bpp 线性桌面，支持
    640×480、800×600、1024×768、1280×1024、1600×1200。
  - 基于 EDK2 `FrameBufferBltLib` 实现 Blt / VideoFill；UEFI 控制台、
    Boot Manager、Shell 和 32 位 Linux EFI 均可正常显示。
  - 使用 `-vga none -device voodoo3-vga` 即可，**不需要** Voodoo3 的
    VGA BIOS（`3k12sd.rom`）；`-vga std` 仍由原来的 `QemuVideoDxe`
    驱动。
  - 已验证：MoeRain POST 画面（800×600）、UEFI Shell、Alpine Linux
    3.20 i686 启动到登录提示符。
- `edk2-kt600-ia32.patch` 更新：加入 `MoeRainPkg/Voodoo3GopDxe`，并在
  `OvmfPkgIa32.dsc` / `.fdf` 中注册。
- `OVMF-IA32.fd` 重新构建（4 MB）；`kt600-runtime-win64.zip` 同步更新
  固件与 README（新增 Voodoo3 UEFI 用法）。

MoeRain C-KT600L — QEMU `kt600` v0.3.0
========================================

Third public snapshot. Adds a Roland **MPU-401** MIDI interface that
forwards the guest MIDI stream to a host WinMM output device.

新增（v0.3.0）
--------------

- **Roland MPU-401**：新增 ISA 设备 `mpu401`（`-device mpu401`）：
  - 经典两端口接口，默认 I/O `0x330/0x331`、IRQ 5（IRQ 9 在 kt600 上
    被 ACPI SCI 占用）。
  - UART 模式：数据端口的 MIDI 字节流支持 running status、SysEx 和
    realtime 消息，转发到宿主机 MIDI 输出（Windows WinMM）。
  - 智能模式：复位、进入 UART、版本 / 修订查询，其余命令回 ACK。
  - `output=<n>` 选择宿主 MIDI 设备；省略时在启动时（POST 之前）列出
    本机设备并提示输入编号；stdin 不是控制台时自动选 0，
    `QEMU_MPU401_PROMPT=1` 可强制显示选择列表。
  - 已验证：HMP 直接访问寄存器完成复位、UART 切换、音符 / 音色 / SysEx，
    trace 显示 WinMM 收到对应的 short / long message。
- 修复 `qemu-kt600.patch`：补上 `hw/ide/trace-events` 中的 VT6420 SCR
  跟踪事件（v0.2.0 补丁遗漏了它，从补丁重建 QEMU 会链接失败）。
- `kt600-runtime-win64.zip`：更新 QEMU 可执行文件与 README（新增
  MPU-401 章节）。

MoeRain C-KT600L — QEMU `kt600` v0.2.0
========================================

Second public snapshot. Adds a **32-bit UEFI firmware** built from
EDK2/OVMF with the MoeRain POST splash, alongside the existing
SeaAwardBIOS path for Windows XP/2000.

新增（v0.2.0）
--------------

- **32 位 UEFI 固件 `OVMF-IA32.fd`**（4 MB，IA32/OVMF）：
  - 启动时显示 MoeRain 的 Award/AMI 风格 POST 画面（CPU、内存、
    IDE、PCI 设备表），带 Energy Star/EPA 标志。
  - 恢复上游已移除的 OVMF IA32 平台，并为 KT600 `1106:3189` /
    VT8237 增加 VIA 支持：PM base `0x4000`、ACPI 定时器、
    `ResetShutdown`（S5）、PIRQ 路由。
  - 修复 IA32 `UefiCpuPkg/CpuDxe/CpuMp.c` 中 `AllocatePages` 的
    8 字节写越界（覆盖栈上返回地址）；修复 IA32 DxeIpl 在无 NX
    的 Athlon XP 上不建立 PAE 页表、导致 CpuDxe 内存属性协议
    ASSERT 的问题。
  - 已验证：UEFI Shell、Alpine Linux 3.20 i686（`BOOTIA32.EFI`）
    启动到登录提示符、UEFI 下 `reset -s` 关机。
  - Windows XP / 2000 **不支持 UEFI 启动**，仍需使用 `bios.bin`。
- 新增源码补丁 `edk2-kt600-ia32.patch`（应用到
  `EastCation/moerain-ovmf` 的 `moerain` 分支，commit `55b2bd600e`）。
- `kt600-runtime-win64.zip` 加入 `OVMF-IA32.fd` 并更新 README。
- QEMU 代码与 `qemu-kt600.patch` 相对 v0.1.0 **未变化**。

v0.1.0（2026-12-04）
====================

First public snapshot of the VIA **KT600 + VT8237** Socket A machine
(MoeRain C-KT600L), targeting 32-bit Linux and Windows XP/2000.

Update 2026-12-05
-----------------
- AC'97: report the VIA VT1612A codec IDs (`1106:1612`), subsystem
  `1106:4552`, revision `0x60`; implement byte-lane access to the AC'97
  command register so the VIA WDM driver's 8/16-bit accesses work.
  `VIAUDIO.INF` now matches and installs.
- SATA (VT6420): expose BAR 5 (SStatus/SError/SControl) as a 256-byte
  **I/O** window instead of MMIO.  The Windows `viamraid` driver reads the
  SCRs with `ScsiPortReadPortUlong` (`IN`); with an MMIO BAR5 those reads
  hit an unassigned port and return `0xff`, so the driver saw `DET=0xf` on
  every channel and failed `HwInitialize` with Code 10.  The controller now
  initialises correctly.  Also allow the guest to write `PCI_CLASS_PROG`
  (`viamraid` writes `0x01048f06`, prog-if `0x80` -> `0x8f`) and expose
  subsystem `1106:3149`.
- Runtime: every install/start script now passes `-audio sdl`; bundled QEMU
  executable refreshed to include the fixes above.
- `hayes-modem`: new ISA Hayes-compatible modem (`-device hayes-modem,attach=COM2`;
  `attach=COM1..COM4`, default COM2).  Implements a 16550-style serial port,
  standard AT commands, dial (`ATDT0`, `ATDT0.0.0.0`, ...), and PPP with
  LCP/IPCP and no authentication.  Each instance has its own Slirp network
  (`10.0.3.0/24`: host `10.0.3.2`, guest `10.0.3.15`, DNS `10.0.3.3`).
  Runtime scripts now pass `-serial null` and the modem.
- Machine option `mc97`: `-M kt600,mc97=off` hides the VT8237 MC'97
  modem codec (PCI function 6, `1106:3068`).  It is only a placeholder
  (no Windows driver, and Linux `via82xx_modem` needs full codec
  emulation), so it can be removed from the device tree.  Default is
  `mc97=on`, matching real hardware.

Tested
------
- Windows XP SP3 (Simplified Chinese) installs and boots from PATA.
- Alpine Linux 6.6 (32-bit) boots to login over serial.
- 3× UHCI + 1× EHCI (VT8237 topology), RTL8139, PS/2 keyboard/mouse,
  2× serial, parallel, floppy.
- ACPI: VIA PM + 4-bit PIRQ links at 10/10/11/11, no errors.
- VT8237 AC'97: VIA WDM driver (`VIAUDIO.INF`) installs and programs the
  codec; runtime scripts use `-audio sdl`.
- VT6420 SATA: the Windows `viamraid` driver initialises, stays enabled and
  polls SStatus; Device Manager shows “VIA RAID Controller - 3149” with no
  error, both with and without a disk.  A disk attached to `sata.0` is
  enumerated.
- Modem: Windows 2000 + “Standard 33600 bps Modem” on COM2; dialing `0`
  gives `ATDT0` -> `CONNECT` -> LCP/IPCP -> PPP adapter `10.0.3.15`.
  `ping 10.0.3.2`, `ping 10.0.3.3` and `ping 8.8.8.8` all succeed.
  Linux (Alpine + pppd) on the same `kt600` machine also connects and
  browses via `wget`/DNS.

Assets
------
- `qemu-kt600.patch` — apply to QEMU **v11.2.0-rc3** (`f210851c08`).
- `qemu-voodoo3.patch` — optional 3dfx Voodoo3/Banshee PCI device
  (ported from 86Box, GPL-2.0-or-later). Adds `voodoo3` and `voodoo3-vga`.
- `seaawardbios-kt600.patch` — apply to [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS).
- `edk2-kt600-ia32.patch` — apply to
  [EastCation/moerain-ovmf](https://github.com/EastCation/moerain-ovmf)
  (`moerain`, `55b2bd600e`) to build the 32-bit UEFI firmware.
- `bios.bin` — prebuilt SeaAwardBIOS firmware (262144 bytes).
- `OVMF-IA32.fd` — prebuilt 32-bit UEFI firmware (4194304 bytes).

Runtime package (Windows x64)
-----------------------------
`kt600-runtime-win64.zip` (≈ 72 MB) is a self-contained portable build:
QEMU exe + DLLs + `pc-bios` + `bios.bin` + `OVMF-IA32.fd` + `drivers.iso` +
install/start scripts.

Extract anywhere, then:
- `install-xp.bat "D:\ISOs\winxp.iso"` — create disk and boot XP setup
- `install-2000.bat "D:\ISOs\win2000.iso"` — same for Windows 2000
- `start-xp.bat` / `start-2000.bat` — boot an installed system

32-bit UEFI (Linux only; XP/2000 cannot boot UEFI):
`qemu-system-x86_64.exe -M kt600 -bios OVMF-IA32.fd -m 512 -vga std -cdrom <iso>`

Optional 3dfx Voodoo3 as the primary display (supply your own Voodoo3 BIOS;
none is bundled):
- `install-xp-voodoo3.bat "D:\ISOs\winxp.iso" [voodoo3.rom]`
- `start-xp-voodoo3.bat [voodoo3.rom]`
- or directly: `-device voodoo3-vga,romfile=D:\path\3k12sd.rom`
  (no `-vga` needed; `voodoo3-vga` is detected as the only primary VGA).

On first boot press a key at the CD prompt; on the post-copy reboot press
nothing so it continues from the hard disk.

Runtime includes `SDL2.dll` (the bundled QEMU links SDL2; `SDL3.dll` is also
present for builds that need it).

SHA-256: `dba503f9598e27653ccd2d280eb596d1a94414098c0dc4c3de9e616d6370d373`

Build
-----
See `README.md` in the repository.

Known approximations
--------------------
- KT600 northbridge is an i440fx subclass (PCI ID `1106:3189`, PAM 0x59).
- VT82C686B PM reused for the VT8237.
- VT6420 SATA register layout.
- The real H-KT600L BIOS (`Hkt600lv140.bin`) is a compressed Award image and
  does **not** boot in QEMU — it needs the real KT600 shadow path. See
  `docs/real-bios-notes.md`.

Provenance
----------
This is a **personal** project, **not** QEMU upstream. It was developed with
AI assistance. Do **not** submit these patches to QEMU. See `NOTICE.md`.
