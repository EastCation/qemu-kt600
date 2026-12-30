# Longhorn 3706 / KT600 / FX5600 本地实验包

安装入口：`Install-Longhorn3706.cmd`。首次创建独立的 20 GiB 动态 VHD 和空白 NVRAM，已有文件保留。
日常运行：`Run-Longhorn3706.cmd`；检查文件：`Run-Longhorn3706.cmd --check`。
安装仅首次从光盘启动，安装程序重启后从硬盘继续。磁盘与 NVRAM 不和 Vista / XP 共用。

默认 ISO 为 `D:\usa_3706__x86fre.pro_longhorn.iso`，可通过 `LH3706_ISO` 指定其他路径。
准备时发现该 ISO 实际大小 510343307 字节，ISO 卷声明 510943232 字节，缺少 599925 字节；
21 个目录项超出文件尾部，包括 WINNTUPG 下的 OEM 升级文件。未修改、补零或修复原镜像。
这可能造成安装或升级失败；建议使用完整介质。3706 的完整安装与驱动兼容性尚未验收。

## 时间炸弹

默认每次启动向客户机提供 `2002-11-01T12:00:00`，使用 `-rtc clock=vm`，并默认关闭网络。
宿主机日期不变。这是历史日期运行环境，不修改系统文件或移除到期检查。
不要在客户机启用自动网络校时或设置为现代日期；客户机时间仍会随运行推进，长期开机可能到期。
可设置 `LH3706_RTC` 更换日期；若安装程序拒绝此日期，应先确认镜像版本和对应有效日期。
不保证回拨日期能恢复已经记录到期状态的现有安装。

## 运行条件

Windows x64，启用 Windows Hypervisor Platform 和硬件虚拟化；默认 WHPX、Vulkan、SDL 声音与 stdio monitor。
`NV31_RENDERER=off` 可选择 CPU 渲染；`LH3706_ACCEL=tcg,thread=multi` 可用于兼容性诊断。
默认 AC'97；当前 VT8237 DXS0 是本地实验修补，真实声音尚待验收。
安装过程中不要同时启动两个访问同一 VHD 的实例。

本机目录已放置自有显卡 ROM。公开 ZIP 不含专有显卡 ROM：请自行提供匹配 FX5600 的合法 ROM，
放为 `runtime\nv31-whpx-fastpost.rom`，或设置 `NV31_VBIOS`。文件名不代表已执行 fastpost 修改；
普通 ROM 在 WHPX 下可能因 BIOS 横幅延时而启动较慢。
系统 ISO、客户机磁盘、NVRAM、产品密钥和 NVIDIA 驱动均不随公开包分发。

## 验证边界与来源

用户已确认 FX5600 Aero 完全可用，已有 Longhorn 4074 和 Vista 实际验收。
该结论不代表 Longhorn 3706 已完成安装，也不代表完整 FX5600 或通用游戏兼容实现。
本包包含最新 NV31 DDC / PMPEG、CF9 reset 及 AC'97 DXS0 本地调试改动。
源码快照与完整组合补丁见同一 GitHub Release；许可证见 `licenses`。
这是含 AI 辅助代码的个人实验分支，不是 QEMU 官方版本，不用于 QEMU 上游贡献。
