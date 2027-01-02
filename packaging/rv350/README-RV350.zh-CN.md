# RV350 通用运行包 — 2027-01-02 / Windows x64

独立下游 QEMU v11.2.0-rc3 (`f210851c08`) + VIA KT600/VT8237 + Radeon
RV350。支持 TCG/WHPX 执行客体 CPU、CPU/Vulkan 执行图形光栅路径。
这不是完整硬件实现：顶点、2D、扫描输出仍有 CPU 路径；线段反馈等状态
保留软件回退。SDL 软件呈现不关闭 RV350 Vulkan。

## 运行

1. 解压整个运行包。宿主需 Windows x64；默认 Vulkan 渲染需支持 Vulkan 1.3
   的 GPU 驱动。Vista/Win7 默认还需启用 Windows Hypervisor Platform。
2. 自备合法系统盘 `hdd.vhd` 和显卡 BIOS `rv350.rom`，放在启动脚本旁。
   本包不包含 Windows、客体驱动、系统盘或专有显卡 BIOS。
3. Longhorn 5219 运行 `Run-Longhorn5219.cmd`（TCG），Vista 运行
   `Run-Vista.cmd`（WHPX），Windows 7 运行 `Run-Win7.cmd`（WHPX）。
   `Run-RV350.cmd` 默认采用 Vista 配置。
   已安装的显卡驱动必须支持 Radeon 9600/9550/X1050；系统初次枚举 AGP
   设备可能要求重启。不会自动下载或注入客体驱动。

所有入口均使用 AGP；PCI 模式在已测 Vista/Win7 驱动下报告代码 43。
Win7 入口同时设置 `-machine ...,vmport=off` 与
`-cpu host,vmware-cpuid-freq=off`，移除可选 VMware 端口及配套频率接口声明。
这是本次排除 `atikmdag.sys+0xCD4E1` 蓝屏后通过 Aero 验收的配置；
只关闭端口而保留 VMware CPUID 声明的对照曾停在启动管理器。
Vista 保持已验收配置。所有入口均允许来宾正常重启，不带诊断暂停选项。

默认**直接读写 `hdd.vhd`**，不创建磁盘备份或差分盘。
不同系统应分别解压，或分别设置 `RV350_BASE`；不可把 Vista 磁盘当成
Win7 使用，也不可让多个实例同时写同一磁盘。NVRAM 按系统保存到 `data/`；
如有原 `nvram.bin` 则复制，否则创建空白映像。退出后更改保留。
从旧包升级时，如已有未合并的 qcow2 差分盘，须显式指定该盘及格式，
不可只打开它的旧 VHD backing 并期待看到差分盘中的改动。

可设置绝对路径：

```bat
set "RV350_BASE=D:\VMs\Windows7\hdd.vhd"
set "RV350_VBIOS=D:\ROMs\radeon9600.rom"
Run-Win7.cmd
```

使用已有 qcow2：

```bat
set "RV350_DISK=D:\VMs\Windows7\win7.qcow2"
set "RV350_DISK_FORMAT=qcow2"
Run-Win7.cmd
```

其他环境变量：`RV350_BASE_FORMAT`（默认 vpc）、`RV350_DISK`（已有磁盘）、
`RV350_DISK_FORMAT`（默认继承 BASE_FORMAT）、`RV350_ACCEL=tcg|whpx`、
`RV350_CPU`（默认 TCG 为 athlon-xp，WHPX 为 host；Win7 WHPX 配套关闭 VMware CPUID）、
`RV350_NVRAM`、`RV350_RENDERER=on|off|auto`（默认 on）、`RV350_NIC`
（默认 rtl8139）。`--check` 只检查必需文件，不创建或启动虚拟机。

保留 PS/2，另启用普通 USB 相对鼠标。SDL 按 RV350 来宾报告的位置绘制
硬件光标，避免宿主和来宾加速差异造成点击偏移。Ctrl+Alt 释放捕获；
Ctrl+Alt+2 打开交互式 Monitor，Ctrl+Alt+1 返回显示。

## Chess Titans 实测截图

Longhorn 5219，TCG + AGP，原客体驱动。修复大批次绘制被丢弃、DXT 压缩块
平铺及 ZMASK 深度清除后，棋盘纹理和双方棋子恢复，重绘未再观察到旧黑块。

![5219 Chess Titans，Vulkan 渲染](../../docs/images/rv350-5219-chess-vulkan.png)

![同一客体临时切换 CPU 渲染后的重绘](../../docs/images/rv350-5219-chess-cpu.png)

CPU 图为同一次运行中经调试器在绘制边界切换后采集，随后已恢复 Vulkan；
不是独立 CPU 冷启动验证。两后端各 160 项回归通过、2 项环境跳过。
Vista/Win7 Aero 的用户验收来自此前版本，本次未在这两个系统重新做完整验收。
完整对局、全部画质选项与长期稳定性尚未覆盖。

## 源码与构建

同一 Release 的 `qemu-kt600-rv350-source.zip` 为对应源码，
`qemu-kt600-rv350.patch` 是基于 `f210851c08` 的独立组合补丁，不叠加旧补丁。
源码树标识与构建选项见包内 `source/`，校验见 `manifest-sha256.txt`。
依赖版本、许可证及源码位置同样随包提供。

在 MSYS2 MinGW64 环境安装 QEMU 所需编译依赖、Vulkan headers 和 `glslc`
（shaderc），在新构建目录运行：

```sh
../configure --target-list=x86_64-softmmu --disable-docs --disable-werror
meson configure -Drv350_vulkan=enabled .
ninja qemu-system-x86_64.exe qemu-img.exe tests/qtest/rv350-test.exe tests/qtest/kt600-test.exe
```

验证结果见 `validation/` 与仓库 `docs/rv350-release.zh-CN.md`。寄存器回归
通过不等于所有游戏或操作系统均通过；当前发布只声明实际完成的验证。
本包保留现有 NV31/Voodoo3、音频和打印机等实验源码，本次不重新验收全部
设备。PPPoE 仍为独立补丁，未编入此二进制。

GPL-2.0-or-later；第三方许可证保留。含 AI 辅助代码，非 QEMU 官方版本，
不用于 QEMU 上游贡献。
