# RV350-Release

2027-01-01，独立下游 QEMU v11.2.0-rc3（`f210851c08`）的 RV350 运行包。
Vista 与 Windows 7 的 Aero 已由用户分别确认正常，均采用 WHPX + AGP RV350。

## 内容与用法

- `KT600-RV350-win64.zip`：Windows x64 QEMU、DLL、开放固件、启动器、许可证、构建信息与验证记录。
- `qemu-kt600-rv350-source.zip`：与二进制配套的完整 QEMU 源码快照。
- `qemu-kt600-rv350.patch`：对基线 `f210851c08` 的独立组合补丁，可直接应用，不叠加已有设备补丁。
- `SHA256SUMS.txt` 与 `package-validation.json`：资产校验和与运行包烟测结果。

入口和持久差分盘说明见 [运行说明](../packaging/rv350/README-RV350.zh-CN.md)。
用户自备系统盘、原版显示驱动与 `rv350.rom`；发行包不包含这些文件。
保留 PS/2，增加 USB 相对鼠标，默认 SDL 软件呈现和交互 Monitor。
不带重启暂停诊断选项。WHPX 执行 CPU，Vulkan 执行已支持光栅路径。

## 本次修复

实现 RV350 的 Vulkan 光栅、PVS 并行标量、ATRM、纹理 DXT/Cube/mip/
各向异性及 16 位颜色/深度路径，修正宏平铺 XOR 地址与 SDL 来宾光标定位。
补齐 WHPX MMIO `PUSH r/m` 指令语义，修复 Win7 初始化时的栈失衡与 `0xFC`。
驱动、寄存器与光标细节见 [实现记录](rv350-vulkan.zh-CN.md)。

Win7 的另一处 `0x8E` 位于 `atikmdag.sys+0xCD4E1`：已提取驱动在
查询 VMware GETVERSION 端口后进入低地址写入分支。Win7 启动器使用
`-machine ...,vmport=off -cpu host,vmware-cpuid-freq=off`，配套移除可选
VMware 端口和频率接口声明；保持驱动文件不变。单独关闭端口的对照曾
停在启动管理器 `0xC000000E`，不可省略配套 CPU 参数。Vista 保持验收配置。
PCI 模式在这两个系统中报告代码 43，因此本次发行固定使用 AGP。

## 验证范围

- Vista：用户确认 Aero、鼠标定位正常；修复版 QEMU 实际记录 Vulkan 绘制。
- Win7：用户安装驱动后，在上述最终 AGP 配置中确认 Aero 正常，并授权最终发布。
  同一二进制的一次采样为 5,876 次 Vulkan 绘制、26,680 个三角形、2,269 个点，
  该次采样的软件三角形/点与状态回退计数为零。
- RV350 既有完整自动回归：CPU、RTX 4060、Radeon 780M 各 160 项，
  各 159 项通过、1 项平台跳过；KT600 8 项、显示回归 24 项通过。
- WHPX MMIO PUSH：修复版 10 组通过，旧二进制首组失败；含 16/32/64 位、
  段覆盖、SP/ESP/RSP 源地址、栈宽度与算术标志保留。WHPX 断点/detach 回归通过。
- 打包另验证：组合补丁还原源码树、ZIP CRC 与 SHA256、隔离 DLL 环境、
  两个入口的 `--check`，以及两块宿主 GPU 的 WHPX/AGP/Vulkan 初始化。

自动回归、打包烟测和客体交互验收分别记录，不能互相替代。
尚非完整硬件或全 Vulkan 实现：顶点、2D、扫描输出仍有 CPU 路径，
未支持的状态仍可回退。未宣称所有游戏、驱动、宿主平台或长期稳定性均通过。
当前 WHPX 启动仍会输出 interrupt vector 0 与 TscDeadline 寄存器设置警告；
已验收配置中未据此观察到阻止 Aero 的问题，警告本身尚未修复。
现有音频、NV31、Voodoo3、打印机等实验源码保留，本次不重新验收全部设备。
PPPoE 为独立可选补丁，未编入此运行包。

遵守 QEMU 与第三方许可证及来源标注；含 AI 辅助代码，仅面向独立下游发行，
不提交到 QEMU 官方上游。固件、依赖版本、构建选项和源码位置随包提供。
