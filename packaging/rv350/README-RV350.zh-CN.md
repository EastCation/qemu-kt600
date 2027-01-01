# RV350-Release — Windows x64 运行包

独立下游 QEMU v11.2.0-rc3 (`f210851c08`) + VIA KT600/VT8237 + Radeon
RV350。使用 WHPX 执行客体 CPU、Vulkan 执行已支持的图形光栅路径。
这不是完整硬件实现：顶点、2D、扫描输出仍有 CPU 路径；线段反馈等状态
保留软件回退。SDL 软件呈现不关闭 RV350 Vulkan。

## 运行

1. 解压整个运行包。宿主需 Windows x64、WHPX 和支持 Vulkan 1.3 的 GPU 驱动。
2. 自备合法系统盘 `hdd.vhd` 和显卡 BIOS `rv350.rom`，放在启动脚本旁。
   本包不包含 Windows、客体驱动、系统盘或专有显卡 BIOS。
3. Vista 运行 `Run-Vista.cmd`，Windows 7 运行 `Run-Win7.cmd`。
   已安装的显卡驱动必须支持 Radeon 9600/9550/X1050；系统初次枚举 AGP
   设备可能要求重启。不会自动下载或注入客体驱动。

两套入口均使用 AGP；PCI 模式在已测 Vista/Win7 驱动下报告代码 43。
Win7 入口同时设置 `-machine ...,vmport=off` 与
`-cpu host,vmware-cpuid-freq=off`，移除可选 VMware 端口及配套频率接口声明。
这是本次排除 `atikmdag.sys+0xCD4E1` 蓝屏后通过 Aero 验收的配置；
只关闭端口而保留 VMware CPUID 声明的对照曾停在启动管理器。
Vista 保持已验收配置。两个入口均允许来宾正常重启，不带诊断暂停选项。

默认创建 `data/vista.qcow2` 或 `data/win7.qcow2` 持久差分盘，原 VHD 为
只读 backing。**两个入口默认使用同一个 `hdd.vhd` 名称；不同系统应分别
解压，或分别设置 `RV350_BASE`，不可把 Vista 磁盘当成 Win7 使用。**
不允许多个实例同时写同一差分盘。NVRAM 独立保存；如有原 `nvram.bin`
则复制，否则创建空白映像。退出后更改保留；不自动合并回原 VHD。

可设置绝对路径：

```bat
set "RV350_BASE=D:\VMs\Windows7\hdd.vhd"
set "RV350_VBIOS=D:\ROMs\radeon9600.rom"
Run-Win7.cmd
```

其他环境变量：`RV350_BASE_FORMAT`（默认 vpc）、`RV350_DISK`（已有 qcow2）、
`RV350_NVRAM`、`RV350_RENDERER=on|off|auto`（默认 on）、`RV350_NIC`
（默认 rtl8139）。`--check` 只检查必需文件，不创建或启动虚拟机。

保留 PS/2，另启用普通 USB 相对鼠标。SDL 按 RV350 来宾报告的位置绘制
硬件光标，避免宿主和来宾加速差异造成点击偏移。Ctrl+Alt 释放捕获；
Ctrl+Alt+2 打开交互式 Monitor，Ctrl+Alt+1 返回显示。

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
