# KT600 独立北桥本地实验

KT600 使用独立的 `kt600-pcihost`（继承 `pci-host-bridge`）和
`kt600-host`（继承 `pci-device`）。不再实例化 i440FX，也不依赖 Intel
PAM 实现。主机桥的 QOM 路径为 `/machine/kt600`，ACPI 从该路径查询 PCI
地址空洞。PCI 标识保持 `1106:3189`，revision `80`。

这些改动用于本地实验，不用于 QEMU 上游贡献。旧版本保存的 KT600 虚拟机状态
不保证兼容：北桥类型、QOM 路径及迁移状态名称均已改变。

## 可选 AGP 实验路径

本地源码提供默认关闭的 AGP 路径，使用以下设备参数启用：

```text
-global kt600-host.agp=on
-device kt600-agp-bridge,id=agp,addr=01.0
-device rv350-vga,bus=agp,addr=00.0,agp=on
```

北桥提供 AGP 3 capability、BAR0 aperture、`90h` 控制、`94h` 大小及
`98h` GATT 基址寄存器；支持 4–256 MiB 窗口，复位大小为 128 MiB。
GATT 使用 4 KiB 页及 32 位物理页地址，每次访问重新读取页表。
页表及目标必须位于可写普通 RAM，拒绝 MMIO、ROM 和递归 aperture 映射。
独立 `1106:b198` PCI 桥将 RV350 放在下级总线上；RV350 根据
`MC_AGP_LOCATION`、`AGP_BASE` 和 `AGP_BASE_2` 将 GPU 地址送入该窗口。

已验证 qtest 的窗口探测、跨页访问、重映射、复位、非法映射拒绝及
RV350 命令读取和 scratch 写回。2027-01-01 的 Vista WHPX 试验中，系统自带
WDDM 驱动已将 `AGP_BASE` 配置为 `e8000000h`、`MC_AGP_LOCATION` 配置为
`efffe800h`，并进入后续 GPU 初始化。WHPX 分支采集还确认窗口检查
`2e722h` 的结果从失败变为成功（`2e788h` 处 `EBX=1`）。系统自带
AGP 驱动配置 `98h=00201000h`，并使用 `90h` 的 `100h/180h` 切换刷新
页表转换。当前仍在等待未实现的
`1fc0h/1fc4h` 寄存器；尚未完成驱动启动，也未验证 Aero。
不代表已完整模拟 KT600 的全部 AGP 时序和寄存器，也未验证该配置迁移。

## 固件兼容行为

默认 `legacy-pam=on`，提供现有 SeaBIOS 配置所需的 Intel 风格寄存器接口。
该选项不改变设备继承关系。

```powershell
.\build\qemu-system-x86_64.exe -L .\pc-bios -M kt600,printer=off -accel tcg -m 256
```

测试真实 VIA 主板 BIOS 时必须关闭兼容行为：

```powershell
.\build\qemu-system-x86_64.exe -L .\pc-bios -M kt600,printer=off,legacy-pam=off -accel tcg -m 256 -bios .\BIOS.bin
```

`legacy-pam=off` 使用以下 VIA shadow 控制布局：

| PCI 配置寄存器 | 地址范围 | 粒度 |
| --- | --- | --- |
| `61h` | `C0000–CFFFF` | 每两位控制 16 KiB |
| `62h` | `D0000–DFFFF` | 每两位控制 16 KiB |
| `63h[7:6]` | `E0000–EFFFF` | 64 KiB |
| `63h[5:4]` | `F0000–FFFFF` | 64 KiB |

两位编码：`00` 读外部；`01` 读外部、写 shadow RAM；`10` 读 shadow RAM、
禁止写 shadow RAM；`11` 读写 shadow RAM。原生模式下写 `59h–5Fh` 不会改变
ROM shadow 映射。

当前“读外部、写 RAM”通过进入该模式时保存外部 ROM 内容实现，因此适用于
启动期间不改变内容的 BIOS/选件 ROM；不等价于完整的动态 PCI 转发。
`10` 模式在切换时复制 shadow RAM 到可直接取指的 ROM 映射，并丢弃写入，
没有实现转发到外部可写设备；进入该模式后其他路径对底层 RAM 的改动不会同步。

## 实现范围

本阶段实现 PCI 配置端口、独立北桥类型、ROM shadow、复位后的映射恢复和
ACPI 主机桥发现。VIA DRAM 时序/行边界的真实解码、完整 SMRAM 控制、AGP/GART
以及相关配套功能仍未实现。内存容量仍由 QEMU 机型配置决定。

本地验证：Windows 构建通过；KT600 6 项、RTC 16 项、i440FX 4 项、VIA AC97 5 项 qtest
通过。真实 `HKT600L.V14` BIOS 在原生模式下已完成 POST 并进入启动流程：

- 显示 Athlon XP、256 MB 内存及 IDE 检测结果。
- 初始 CMOS 校验错误时载入默认值，按 F1 后完成 PCI 枚举，尝试从 CD 启动。
- 未挂载可启动介质时显示 `DISK BOOT FAILURE`。
- 按 Del 可进入 Phoenix–AwardBIOS CMOS Setup Utility 主菜单。

南桥 `00:11.0` 的 `82h[6]` 表示 RTC 电源域就绪，模型将其实现为始终就绪的
只读位，避免 BIOS 永久等待。语义参考 coreboot 4.8 的 VT8237R 初始化代码：
<https://github.com/coreboot/coreboot/blob/4.8/src/southbridge/via/vt8237r/early_smbus.c>。
只读 shadow 使用 ROM device 映射，避免 MMIO 取指跨页触发本地 TCG 断言。

画面仍提示 `Unknown Flash Type`，Flash 芯片识别与编程未实现。
SeaBIOS 15 秒采样同样未初始化显示，停在早期代码；此前 i440FX 派生版本的
基线采样也未完成启动，因此目前不宣称 SeaBIOS 完整启动回归通过。

## 验证入口

原厂 Award BIOS 配合现有 XP 硬盘时，发现早期复位会发送扇区计数为零的
`INITIALIZE DEVICE PARAMETERS (91h)`，触发 ATA 默认拒绝行为，随后报告
`Primary master hard disk fail`。本地诊断选项
`-device ide-hd,...,x-ignore-zero-specify=on` 将这一次零值请求视为空操作，
保留有效 CHS；默认关闭，不代表已确认的真实硬盘行为。启用后已观察到磁盘读取
及 XP 内核执行，但显示持续黑屏，尚未验证桌面。初次实验存在另一原版 XP 实例
同时访问同组 VHD；随后无其他实例的隔离实验复现了相同停机，磁盘大小和修改时间未变。

### 原厂 BIOS 与实体机 ACPI 对照（2026-12-31）

实体 KT600-8237 / Athlon XP 2500+ 使用 Windows XP SP3，设备管理器的计算机
类型为 `Advanced Configuration and Power Interface (ACPI) PC`。注册表导出的
RSDT 长度为 40 字节，仅引用 FADT，没有 APIC 表。该结果说明不能将模拟器
同样缺少 APIC 表单独归因于 BIOS 或北桥仿真故障。

实体机注册表中的 ACPI 二进制与模拟器内存导出比较：

- DSDT：17478 字节，逐字节相同；SHA256 为
  `9e67d34e82632d426044e0931986680b5cb76957d8163d99d1f2fa2c7c755193`。
- FACS：64 字节，逐字节相同。
- FADT：116 字节，仅 FACS/DSDT 物理地址和相应校验和不同；SCI IRQ 为 9，
  SMI 为 `402fh`，PM 事件/控制/定时器端口为 `4000h/4004h/4008h`，
  GPE0 为 `4020h`，flags 为 `4a5h`，两边一致。
- RSDT：仅 FADT 物理地址及校验和不同。实体机 ACPI 位于 `3fefxxxxh`，
  模拟器位于 `3fffxxxxh`；尚未确定保留内存布局不同的原因。

现有 VHD 内 XP 的 HAL 在早期执行 `HAL: No ACPI APIC Table Found` 分支后停机，
与实体机可运行的 ACPI PIC 类型不同。后续应验证匹配的 HAL 启动路径，不能通过
虚构 APIC 表来掩盖差异，也不能宣称 XP 已成功启动。实体机 HAL 文件版本为
`5.1.2600.5512`，SHA256 为
`a42d3849073b8c17b06122fbbcd91c9c81bda086bb60b7965a79de3a0896ed39`。

进一步只读检查现有 XP VHD，确认其 `system32/hal.dll` 的 SHA256 为
`feba3100fedbd5197c0a67512ff11153c21adad356092bf8b8e197e66152bfcb`，
与镜像自带 `Driver Cache/i386/sp3.cab` 中的 `halaacpi.dll` 完全一致
（ACPI APIC 单处理器版）。同一 CAB 中的 `halacpi.dll` 则与上述实机 HAL
完全一致（ACPI PIC 版）。镜像内 `ntoskrnl.exe` 与实机内核 SHA256 也相同：
`0e9b2c0cc4b3a71c66baaae588260297c23d8998953bfeb9b7a5890c4bcb6b37`。
这为测试匹配的 HAL 提供了直接来源，无需复制实机系统文件或重装系统。

HAL 启动实验只修改独立 QCOW2 覆盖层中已分配的 HAL 数据区，原 VHD 作为
只读 backing；较短的 PIC HAL 末尾补零到原长度，暂不改变 NTFS 元数据。
这是 PE 加载诊断实验，不是正式的 XP HAL 迁移/修复安装方法。启动时再使用
`-snapshot` 丢弃其他系统写入，绝不能 commit 回原盘。仅哈希相同及覆盖层
创建成功不代表启动已验证，结果应以实际采样为准。

修正覆盖层的二进制写入并通过 QEMU 逐字节回读后，90 秒启动实验显示
Windows XP Logo 和进度条，已越过原来的 HAL 错误分支，但尚未到桌面。
单独的内存采样将 CPU 位置解析为 PIC HAL 的 `HalProcessorIdle`，对应
`sti; hlt; ret`，而非之前关闭中断的致命停机；`KiBugCheckData` 为零。
这验证 HAL 类型不匹配是一个启动阻碍，不能据此宣称全部启动问题已解决。
实验结束后原 VHD 的大小和修改时间保持不变。

进一步对照发现，保留 SATA 控制器但不连接 `data.vhd` 后，同一 PIC HAL
覆盖层可启动到 XP 桌面。再次使用部署到实验目录的覆盖层验证，25 秒截图
已到桌面，30 秒发送 `Ctrl+Esc` 后开始菜单正常打开；40 秒结束采样时原盘
大小和修改时间仍未变化。因此现阶段无需重装即可验证原厂 BIOS 的桌面启动，
但只验证了 TCG、RV350 和未附接 SATA 数据盘的配置。

独立入口为实验目录中的 `Run-XP-Award-PIC-HAL.cmd`，使用
`runtime/xp-award-acpi-pic.qcow2`（约 512 KiB）及独立
`runtime/award-pic-hal-cmos.bin`，保留 `-snapshot`。原始启动入口不变。
覆盖层 backing 为原路径的 `hdd.vhd`，不得 commit，也不能脱离原盘单独使用。

附接 SATA 数据盘的对照实验仍停在启动阶段。跟踪末尾可见 SATA 磁盘的
`READ DMA EXT (25h)` 和一次 `ide_dma_cb`，未见后续完成回调；系统初始线程
堆栈涉及 `disk.sys/classpnp.sys/partmgr.sys`。这些证据将后续问题收窄到
SATA 磁盘请求路径，尚不能确定是 DMA、寄存器访问还是中断路由的具体缺陷。
原厂 SATA option ROM 漏检问题也仍未修复。不得将当前桌面成功写成全部 SATA
功能通过，也未验证 WHPX、长期运行、音频或厂商显卡驱动。

实体机 VIA `1106:3149 rev80` 的 `viamraid` 驱动正常，并枚举到
`ST912082 2AS` 磁盘。模拟器 SATA 固件仍显示无盘；独立 I/O 跟踪观察到其写
BAR5 的 `+04h/+44h/+84h/+c4h`，尚未定位检测失败原因。以上注册表信息
不涵盖所有原始固件表，不包含实机原始 PCI 配置空间。

`tests/qtest/kt600-test.c` 验证 PCI 标识、DRAM 寄存器不误改 ROM 映射、VIA
shadow 复制与写保护、C/D 分段控制、SeaBIOS 兼容映射、复位恢复，以及 RTC
电源域就绪位在字节/字/双字写入和复位后的行为。

## CMOS 文件和光盘启动

通过 `-M kt600,legacy-pam=off,nvram=NVRAM.bin` 启用 CMOS 持久化。
不指定 `nvram` 时仍使用易失性 CMOS。文件不存在时自动创建；已有文件必须为
512 字节，否则拒绝启动且不改写原文件。前 128 字节对应 `70h/71h`，接下来
128 字节对应扩展 CMOS `74h/75h`，余下空间保留。RTC 时间和世纪字节沿用
QEMU 时钟设置，冷启动不恢复 shutdown status。

原生模式关闭 IBM PS/2 的 CMOS `37h` 世纪别名，因为此 Award BIOS 将其作为
普通配置字节，并启用扩展 CMOS。客体配置写入会同步到文件。
已用真实 BIOS 执行 Setup 保存，然后退出 QEMU 并重新启动：无须 F1，直接从
光盘引导，原来的 CMOS checksum error 已消失。根目录 `NVRAM.bin` 为该次
实验保存的文件。qtest 还验证了配置字节、扩展 CMOS 在复位及进程重启后恢复。
Windows 的 QEMU block 文件后端不提供此处所需的独占锁，多个实例必须使用
不同的 NVRAM 文件；不要同时打开同一个 `NVRAM.bin`。

标准机型选项 `usb=off` 现在可禁用三组 UHCI 和一组 EHCI，用于排查 USB
驱动启动问题；默认仍启用全部控制器。键盘使用 PS/2，不依赖 USB。
此 Award BIOS 在完全移除 USB 控制器的对照中停在开机 Logo，故不能将该选项
作为真实 BIOS 下 ReactOS 的现成启动方案。

以下命令使用只读光盘，不需要硬盘：

```powershell
.\build\qemu-system-x86_64.exe -L .\pc-bios `
  -M kt600,printer=off,legacy-pam=off,nvram=NVRAM.bin `
  -bios .\BIOS.bin -accel tcg -m 512 -boot d `
  -drive "file=F:/Temp/opencode/kt600-bios-analysis/alpine-standard-3.25.1-x86.iso,media=cdrom,if=ide,index=2,readonly=on,format=raw" `
  -nic none -audio none
```

初次启动出现 CMOS 错误时，按 Del 进入 Setup，F10 保存并确认。
ReactOS 光盘可将 `file=` 替换为 `F:/ISOs/ReactOS-0.4.16-i386.iso`。
选择独立显卡时，在上述命令后追加其中一组参数：

```powershell
-vga none -device "nv31-vga,romfile=H:/86slop/bios/fx5600.rom"
-vga none -device "rv350-vga,romfile=H:/Windows XP KT600/runtime/rv350.rom"
```

2026-12-30 本地实验，真实 Award BIOS、512 MiB、只读 IDE CD-ROM：

| 光盘 / 加速器 | 标准 VGA | NV31 | RV350 |
| --- | --- | --- | --- |
| Alpine standard 3.25.1 x86 / TCG | 登录提示 | 登录提示 | 登录提示 |
| Alpine virt 3.25.1 x86 / TCG | initramfs 恢复 shell | 同左 | 同左 |
| ReactOS 0.4.16 i386 / TCG | LiveCD 运行/安装选择界面 | STOP 0x1E 蓝屏 | LiveCD 运行/安装选择界面 |
| Award BIOS / WHPX | MTRR 写入失败 | 同左 | 同左 |

Alpine standard 三组均完成 OpenRC 初始化、挂载光盘并到达 `localhost login:`。
Alpine virt 在寻找启动介质时失败，因此 KT600 应优先使用 standard 镜像。
显卡结果只覆盖 VBIOS、基本显示和系统控制台，不代表厂商驱动或 3D 加速通过。
USB 中断接线修正后，原始 ReactOS 光盘的最终 120 秒对照中，标准 VGA 和
RV350 均进入包含 “Run ReactOS Live CD” 和 “Install ReactOS” 按钮的图形
选择界面，尚未确认进入桌面。NV31 出现 `STOP 0x0000001E`，参数为
`80000003, 805AF73C, AEE570F4, 00000000`，屏幕指向 `ntoskrnl.exe`；
仅凭此结果不能认定故障来自显卡。上述结果为一次最终对照，不代表长期稳定性。
WHPX 在显示初始化前处理 BIOS 的 `WRMSR 250h` 失败，日志为
`unknown msr 0x250 val 1e1e1e1e1e1e1e1e`、`hr=c0350005` 和
`Unexpected VP exit code 4`；`-cpu host,-mtrr`、`-cpu athlon-xp` 对照同样失败。
该值是 AMD 缓存类型加 DRAM 读写标志，Hyper-V 的 MTRR 接口不接受这些扩展位。
相关位定义对照 coreboot 的
<https://github.com/coreboot/coreboot/blob/main/src/include/cpu/amd/mtrr.h>。
默认配置下真实 BIOS 应使用 TCG。

本地 MTRR 对照实验将 AMD DRAM 标志从提交给 Hyper-V 的值中剥离，并补齐软件
执行路径中的 MTRR 访问后，BIOS 继续前进，但在 `F000:6999` 的 `0F 6E`
指令解码处失败；此前还报告缺少 Jcc/JMP/LOOP 执行器。这说明仅调整 MTRR
不足以实现 WHPX 兼容。该实验未纳入当前源码，补丁保存在
`F:\Temp\opencode\kt600-bios-analysis\whpx-amd-mtrr-experiment.patch`，
仅供继续诊断，不是可用的启动配置。

原生模式的板载 USB `00:10.x` 直接连接 PIRQ[A–D]，与此 BIOS 的 `$PIR`
表一致；普通插槽的轮转规则不能套用到这组设备。修正后 ReactOS 调试启动
已越过 UHCI 初始化并进入图形设备安装界面。该接线修正仅用于
`legacy-pam=off`，兼容模式保留原来的映射。
实测南桥 `54h–57h` 为 `00 B0 E7 50`，即 PIRQ[A–D] 分别路由到
IRQ 11、7、14、5；这与 BIOS 为四个 USB 功能记录的中断号一致。

实验脚本、逐阶段截图、QMP 寄存器与 stderr 保存在
`F:\Temp\opencode\kt600-bios-analysis\compat`。

主机桥连接方式参考 QEMU `hw/pci-host/i440fx.c`，保留其版权与许可声明。
VIA shadow 编码还对照了 86Box 的 `src/chipset/via_apollo.c`：
<https://github.com/86Box/86Box/blob/master/src/chipset/via_apollo.c>。
该对照提供 VIA 同系列寄存器布局参考，不代表已经用 KT600 数据手册验证全部寄存器。
