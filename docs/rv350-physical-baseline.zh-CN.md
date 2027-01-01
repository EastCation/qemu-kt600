# RV350 与实体 Radeon 9600 功能对照

记录日期：2026-12-31。本次以用户确认功能完好的实体 Radeon 9600 为正常基准，
核对下游 `rv350-vga` 的实现差距。实卡不是待排障对象。
最初核对阶段只记录差距；后续已直接修改显卡源码并根据实卡读回校准。
下文保留最初现场记录，最新实现与验证以本节为准。没有操作已有 XP 虚拟机磁盘。

## 实卡读回校准与实现更新

用户返回的 `RV350-results-20261231-211232-3768` 来自同一张正常 Radeon 9600，
驱动为 6.14.10.6635。采集结果为 122 CAPTURED、1 SKIP、0 API errors、
0 file errors，并正常 FINISHED；跳过项为驱动拒绝的 D32 深度格式。
全部图像 CRC32 与 PPM 内容已核对。OpenGL 报告为 `2.0.6067 WinXP Release`。

已直接实现或修正：

- DXT1/3/5 解码、块布局、RGB 与 DXT5 alpha 插值；倒序端点 RGB 行为按实卡校准。
- Cube Map 六面选择与采样；普通深度缓冲的宏/微平铺寻址。
- 单层双线性过滤中间精度；CPU 与 Vulkan 的对应过滤公式同步更新。
- 独立 min/mag 过滤、nearest mip、相邻 mip 混合、有符号 FILTER1 LOD bias 与最细层限制。
- 三角形的透视坐标相邻样本，经 RS 和像素 ALU 传播，用于隐式 LOD；
  TEX/TXP 使用纹理足迹，TXB 在此基础上增加 q 偏置。
- 各向异性过滤解码：区分 min/mag ANISO，并读取 1:1 至 16:1 的倍率限制。
  沿纹理足迹主轴执行有界多点采样，以短轴和倍率限制决定 mip LOD，保留 LOD bias、
  最细 mip 限制及相邻 mip 混合。Cube Map 使用投影后的纹理足迹。

实卡回归通过客体可见的 CP/RS/US 绘制 128×128 图像，
输入复现 Probe 的 11 种格式及 5 种采样状态（nearest、linear、mip nearest、mip linear、anisotropic）。
`import_reference.py` 只从实卡原图生成 SHA256，不以模拟器输出更新期望值。

| 比对范围 | 结果 |
|---|---|
| 9 种格式 × 5 状态 | 45 张完整图像逐字节一致，包括 DXT1/3/5 |
| RGB565、ARGB1555 × 5 状态 | 10 张图仍非精确；完整图像所有通道误差不超过 1 |
| 全套 RV350 qtest | 146 PASS、1 SKIP、0 FAIL；跳过 POSIX 日志路径测试 |
| CPU / RTX 4060 / Radeon 780M | 现有 6 组加速/回退用例均无像素差异；部分用例按设计回退 CPU |

565/1555 的 qtest 保留完整图像真实哈希，并在不匹配时明确记录非精确状态，
对分布在所有源纹素与过滤相位的 1024 个点执行容差 1 检查。
另用 `compare_emulated.py` 核对这 10 张完整图像全部像素，避免将抽样通过当作完整图像一致。
此容差是尚未解决的精度限制，不能算作位精确通过。

Probe 的各向异性状态采用等比例 UV 缩放，实卡的该组读回与三线性状态相同。
因此 45 张精确匹配不能证明斜向各向异性采样点与硬件一致。
新增合成回归分别检查旋转/反向条纹、禁用与 1:1 限制、保留位倍率上限、
8:1/4:1/2:1 对 mip 选择的影响、最细层限制和有符号 LOD bias。
斜向滤波采用主轴近似，最多 16 点；尚未校准实卡的专有采样分布和角度相关优化。

复现：先将 `RV350_CAPTURE_DIR` 指向输出目录，运行 RV350 qtest，随后执行：

```text
python tools/rv350-probe/import_reference.py RESULTS_DIRECTORY tests/qtest/rv350-probe-reference.h
python tools/rv350-probe/compare_emulated.py RESULTS_DIRECTORY CAPTURE_DIRECTORY --output comparison.json
```

可添加 `--strict` 要求全部图像位精确；目前会因上述 565/1555 差异明确失败。

本地完整比对结果为 `F:/Temp/opencode/kt600-rv350/physical-comparison-anisotropic.json`，
完整 qtest 记录为同目录 `qtest-texture-depth.json`。
QEMU 与 qtest 已在当前 Windows MinGW64 配置编译成功；没有验证 Linux 构建或 XP 驱动级运行。
DXT、mip 等状态在 Vulkan 开启时走 CPU 回退，尚未新增这些状态的 GPU 加速。
隐式 LOD 目前接入三角形；点/线导数、硬件 quad 精度、各向异性的硬件精确采样、体纹理、MRT、MSAA、
完整 AGP/副 PCI 功能、视频解码等仍不能称作完整实现。

## 初始核对记录（更新前状态）

## 基准身份与现场记录

实体机为 KT600-8237 / Athlon XP 2500+ / Windows XP Professional SP3，
通过项目 `tools/xp-lan-helper` 采集固定硬件报告，并在用户开启远程输入后操作 dxdiag。

| 项目 | 实体机读取结果 |
|---|---|
| 主显卡 | ATI RADEON 9600 Series，`1002:4150 rev00` |
| 主设备子系统 | `1642:3472` |
| 副显卡功能 | ATI RADEON 9600 Series Secondary，`1002:4170` |
| 副设备子系统 | `1642:3473` |
| 两个 PnP 设备状态 | `ConfigManagerErrorCode=0`，服务 `ati2mtag` |
| 总线描述 | ATI display adapter AGP (0x4150) |
| 显存 | dxdiag 估计总量 128.0 MB |
| DAC 描述 | Internal DAC (400MHz)；这是驱动描述，不是本次测得的工作频率 |
| 桌面 | 1440×900、32 位、60 Hz |
| 显示器 | PnP 标识 `AOC1993`；dxdiag 显示即插即用监视器 |
| 主显示驱动 | `ati2dvag.dll`，`6.14.0010.6635`，2006-08-23 |
| Miniport / DDI | `ati2mtag.sys` / DDI 9 |
| DirectX 运行库 | DirectX 9.0c，`4.09.0000.0904` |
| 加速状态 | DirectDraw、Direct3D、AGP 纹理加速均已启用 |

这里不能仅凭通用驱动名称将实卡进一步认定为特定厂商的“9600 Pro”零售型号，
也没有读取核心/显存时钟、显存颗粒或总线位宽。模拟器名称中的 Pro 不构成实卡型号证据。

现场运行了 dxdiag 的 DirectDraw 与 Direct3D 7、8、9 基本显示测试。
DirectDraw 窗口测试捕获到白色方块；全屏翻转时助手截图为黑色，
用户在实体显示器上确认白色方块正常跳动。此项按现场人工确认记录，
远程截图不能代表全屏翻转表面的实际内容。
Direct3D 7、8、9 均捕获到不同角度的 DirectX 纹理立方体，
最终 dxdiag 三项均显示“所有的测试都很成功”。这些是基本显示基准，
不等于测试了全部 Shader Model 2.0 指令、纹理格式、抗锯齿或 OpenGL 扩展。
测试结束后已关闭本次打开的 dxdiag。

## 逐项对照

“已有回归”指寄存器/显存级自动测试；“本轮实测”指下面列出的本次运行结果。
除明确写为现场读取或 dxdiag 运行的项目外，表中的高级功能是实现检查项，
本次没有读取实卡完整的 `D3DCAPS9`、格式支持表或原始 PCI/MMIO 状态。
因此不能把源码中的缺口描述成已经测出了实卡对应寄存器的精确行为。

| 功能 | RV350 当前状态与证据 | 对照结论 |
|---|---|---|
| 主设备 ID / 修订号 | `1002:4150 rev00`，本轮读取配置空间 | 与实卡一致 |
| 板卡子系统 ID | 默认 `1002:0002`，本轮读取配置空间 | 与实卡 `1642:3472` 不同；不能只改 ID 就认定板卡兼容 |
| `4170` 副 PCI 功能 | function 1 读取 `ffffffff`；header 为单功能 | 缺失，未重现真实主/副功能拓扑 |
| 显存容量 | 默认 BAR0 / VRAM 128 MiB，本轮 `query-pci` 确认 | 默认容量与实卡报告相符；不代表带宽、时序或位宽一致 |
| BAR 布局 | FB 128 MiB、I/O 256 B、MMIO 64 KiB | 模拟器已实现；助手未采集实卡原始 BAR，尚不能逐地址核对 |
| AGP capability / 传输 | 普通 PCI 设备，capability pointer 为 0；使用 AIC PCI GART | 与实卡 AGP 路径有架构差异，不能称作完整 AGP 模拟 |
| PCI 电源管理 capability | capability 链为空 | 未实现 PCI PM capability / D 状态协议 |
| VBIOS / ROM | 支持用户提供 `romfile=` | 未采集实卡 ROM，未完成逐字节、连接器表及板卡初始化对照 |
| Legacy VGA | 复用 VGACommonState；VGA 寄存器、DAC、仲裁与复位有回归 | 有基础实现，实卡启动时序未逐项采集 |
| 显示位深 | 8/15/16/24/32 位扫描输出有回归 | 已实现这些路径，不能据此认定所有实卡显示模式均匹配 |
| 1440×900 桌面尺寸 | 本轮线性与宏/微平铺输出各核对全部 1,296,000 像素 | 尺寸及像素输出通过；没有用实卡 60 Hz 时序逐寄存器校准 |
| PLL / vblank | PPLL/P2PLL、动态 vblank 与寄存器更新有实现和回归 | 功能存在；真实 PLL 锁定、抖动及电气时序不在验证范围 |
| DDC / EDID | GPIO bitbang DDC；默认 Samsung 753DF，也可覆盖模式参数 | 与实卡所接 AOC 显示器不同；不是 RV350 核心绘制能力缺陷 |
| CRTC1 / CRTC2 | 保存两套状态；扫描输出优先 CRTC1，否则选 CRTC2 | CRTC2 路径有回归，但只有一个 QEMU console，不是同时双头输出 |
| 硬件光标 | 有图像/位置、ARGB、软件合成回退及边界检查 | 基础路径已实现；未与实卡光标寄存器或截图逐像素配对 |
| DAC gamma / 色彩 LUT | 有 VGA DAC 调色板；未找到完整独立 gamma 管线 | 不能将 8 位调色板支持等同于完整 gamma ramp 支持 |
| 2D 填充 / BitBLT | 8/15/16/24/32 位、裁剪、掩码、方向和重叠有回归 | 基础 2D 已实现；实卡 DirectDraw 成功不等于模拟器同驱动验收通过 |
| ROP3 / 色键 / Host data | 有 ROP3、颜色比较、host upload 与相应用例 | 仅覆盖接受的格式、笔刷和命令；brush load 等路径明确拒绝 |
| 完整 GUI 线段 / 笔刷引擎 | 未找到完整专用线段引擎；多种 brush datatype 被拒绝 | 不能宣称完整 Radeon 2D GUI 引擎 |
| 显存宏/微平铺与 HDP surface | 显示、2D、纹理共用地址函数；surface 有回归 | 模型内部一致性已验证，未取得实卡 bank/swizzle 数据作外部校准 |
| CP / PM4 | packet 0/1/2、部分 packet 3、ring / IB / GART ring 有回归 | 实现子集；未知 packet 3 记录错误，不是完整微码执行器 |
| FIFO / 完成 / 中断 | 命令同步执行；GUI idle、vblank、INTx 有实现 | 不模拟实卡完整并行队列与延迟；固定空闲 FIFO 状态属于近似 |
| 基本图元 / 顶点读取 | 点、线、三角形、strip/fan、quad；嵌入、VB 和索引路径 | 有实现及多项回归，未逐图元与实卡读回配对 |
| 顶点着色 / TCL | PVS、数学指令、swizzle、viewport、裁剪与剔面 | 有实际执行器；不代表完整 VS 2.0 一致性已通过 |
| 像素着色 / RS / US | 多节点、ALU、纹理访问、kill、颜色和深度输出 | 有实际执行器；未知操作有拒绝/计数，完整 PS 2.0 一致性未验证 |
| 基础 2D 纹理格式 | X8、Y8X8、4444、1555、565、8888 类格式及 swizzle | 明确格式子集；不等同于实卡完整格式表 |
| DXT1 / DXT3 / DXT5 | 软件纹理路径已有块解码和采样 | 已有实卡读回比较；Vulkan 纹理路径仍回退 |
| Cube Map | 软件路径已有面选择和面布局 | 已有实卡采集；Vulkan 纹理路径仍回退 |
| 体纹理 / 3D 纹理 | 描述符和采样器只使用 width/height 与二维坐标 | 未实现完整 volume texture 路径 |
| 纹理投影 | US texture opcode 有除以 q 的路径，但 descriptor 的 PROJECTED 位被拒绝 | 部分实现；不能统称完全不支持或完全支持投影纹理 |
| Mipmap / LOD | 软件路径有隐式导数 LOD、bias、TXB 和 mip 层限制 | 已有数值回归及实卡读回比较；点/线导数和硬件 quad 精度仍有限制 |
| 双线性 / 三线性 / 各向异性 | 软件路径有相邻 mip 混合和最多 16 taps 的主轴采样近似 | 各向异性不宣称硬件精确；Vulkan 当前只准入单层采样 |
| 渲染目标 / MRT | 有 4 组目标寄存器存储，实际像素写入只调用 target 0 | 单目标可用；不能将寄存器数组等同于 MRT 实现 |
| 浮点纹理 / 浮点颜色目标 | 当前纹理与颜色目标解码表没有浮点格式 | 模型没有这些格式路径；实卡具体支持组合尚未采集 |
| 深度 / 模板 | 有 Z16、Z24S8、前后模板、写掩码与运算回归 | 基础实现存在；未与实卡数值精度及所有状态逐项配对 |
| 普通 Z 缓冲平铺 | 普通访问和 color-clear 均有平铺寻址，Vulkan 有 Z24S8 布局对比 | 已有内部一致性回归；未完成实卡全布局外部校准 |
| Alpha test / blend | 常见比较、RGB/alpha 混合、常量、通道掩码有实现和回归 | 基础功能存在；实卡全状态组合未逐项比对 |
| MSAA | 未找到逐 sample 覆盖、sample 存储或 resolve 路径 | 未实现完整多重采样；加速光栅不自动补齐 MSAA |
| HyperZ / ZMASK / 压缩 | 没有完整压缩深度元数据执行；定义的 CLEAR_ZMASK 也不在 CP 分发中 | 完整硬件压缩/快速清除协议缺失 |
| 视频 Overlay / 缩放 / YUV | 未找到完整 OV0 overlay 寄存器及组合输出路径 | 未实现完整视频 overlay；不能用桌面 RGB 输出替代此项 |
| MPEG IDCT | 代码明确记录 ring / coefficient input unsupported；仅保留状态 | 未实现工作执行，不能以 IDCT idle 测试通过声称解码加速可用 |
| DVI / TV-out / 多连接器 | 未找到完整 TMDS / TV encoder / 多输出连接器模型 | 未完成；DDC 可用不代表这些输出设备已经模拟 |
| Vulkan 主机加速 | 已有 RS/US 多节点执行、透视插值、点精灵、混合与 Z24S8；详见 [后端记录](rv350-vulkan.zh-CN.md) | 有 CPU/双 GPU 差分和客体计数；仍有回退，不代表完整 D3D9 或 DWM 视觉验收通过 |
| DX7/8/9 驱动级兼容 | 实卡本轮 dxdiag 均成功；本轮未启动模拟器 XP 系统 | 模拟器仍需在相同驱动/测试下验收，寄存器级测试不能代替 |
| OpenGL ICD / 扩展与游戏 | 本轮未读取实卡 OpenGL 版本、扩展和格式能力 | 保留为独立核对项，不从 DDI 9 或 dxdiag 立方体推断 |

主要源码入口：

- [rv350.h](../hw/display/rv350.h)、[rv350_pci.c](../hw/display/rv350_pci.c)：身份、BAR、EDID、属性、PCI 生命周期。
- [rv350_display.c](../hw/display/rv350_display.c)、[rv350_regs.c](../hw/display/rv350_regs.c)：扫描输出、CRTC、光标、时钟、中断、IDCT 状态。
- [rv350_memory.c](../hw/display/rv350_memory.c)、[rv350_cp.c](../hw/display/rv350_cp.c)：平铺、surface、GART 与命令处理。
- [rv350_2d.c](../hw/display/rv350_2d.c)、[rv350_3d.c](../hw/display/rv350_3d.c)：2D 操作与图元流水线。
- [rv350_vertex.c](../hw/display/rv350_vertex.c)、[rv350_tex.c](../hw/display/rv350_tex.c)、[rv350_pixel.c](../hw/display/rv350_pixel.c)：着色、纹理、颜色及深度处理。
- [rv350_vk.c](../hw/display/rv350_vk.c)、[rv350-test.c](../tests/qtest/rv350-test.c)：加速准入条件及既有回归。

## 本轮模拟器验证

使用当时现有的 `build/qemu-system-x86_64.exe`，SHA256：
`564F2F6B6A47AFBFB80FC15D95B712606FF002A7C96A5F206A57DD5E41C08455`。
此文件与此前优化报告记录的二进制哈希不同，因此本次重新执行既有 RV350 回归，
没有将旧二进制的运行结果直接算作本次验收。

- 既有 129 项 qtest：128 PASS、1 SKIP、0 FAIL；跳过项为 POSIX 日志路径测试。
- 新增无盘检查：PCI 主/副功能、子系统 ID、capability pointer、BAR 大小及 renderer 读取。
- 新增实机桌面尺寸检查：1440×900×32 位，线性 pitch=1440；宏/微平铺 pitch=1536。
  两种布局均核对全部 1,296,000 个输出像素，包括 tile 边界和最后一个不完整 tile band。
- 新增尺寸检查使用 `pc -accel tcg -S -display none -nodefaults -vga none`，
  renderer 为 CPU；没有接入客体磁盘，没有运行 XP 显卡驱动。
- 本次没有编译 QEMU，也没有重新做 Vulkan 性能测量或实卡/模拟器性能对比。

本地证据保存于 `F:/Temp/opencode/kt600-rv350/`：

- `physical-display-baseline.png`：裁切后的实卡 dxdiag 显示信息。
- `physical-ddraw-status.png`：DirectDraw 最终成功状态。
- `physical-d3d7-active-*.png`、`physical-d3d8-active-*.png`、`physical-d3d9-active-*.png`：连续立方体帧。
  早期 D3D7 图片中的横向黑条是本地配对密钥遮挡范围过宽造成的截图处理痕迹，
  不属于实卡画面缺陷；D3D8/9 的 640×480、800×600 截图已取消该遮挡。
- `physical-d3d-status-cropped.png`：D3D7/8/9 全部成功状态。
- `check-physical-baseline.py`、`physical-baseline-emulated.json`：新增无盘检查与结果。
- `qtest-physical-baseline.json`：本轮重新执行的 129 项结果，保留此前报告的数据文件。

完整硬件报告另存于本地，未将密钥、设备序列号或整份报告加入仓库。

## 后续核对顺序

1. 先确定板卡身份与总线目标：保持当前 PCI 兼容路径还是实现真实 AGP/副功能。
   不能仅补设备名称、设置 capability 位或伪造 `4170` 枚举就算实现。
2. 按相同驱动版本采集实卡 D3DCAPS9、纹理/颜色/深度格式、MSAA 组合与 OpenGL 扩展，
   建立客体 API 期望值；当前助手没有文件传输、任意报告执行或 PCI/MMIO 采集接口。
3. 优先补验证普通平铺 Z、DXT、Cube Map、隐式 LOD / 三线性 / 各向异性、MRT，
   分别以小型确定性绘制和读回核对，随后再扩大 shader 覆盖。
4. 在隔离的模拟器实例中使用同版驱动执行相同 dxdiag，再运行特定 D3D/OpenGL 用例。
   保留原盘和当前运行现场；本轮没有操作已有 XP 虚拟机。
5. Overlay、视频解码、多显示器和电源管理单独验收，不由桌面、立方体或 Vulkan 命中率代替。

当前结论是：RV350 已有实际可执行的显示、2D、CP 和部分 3D 流水线，
但与这张正常 Radeon 9600 的完整设备功能仍有明确差距。
本轮建立了实卡身份、基本 DirectX 显示基准和源码缺口清单，
尚未完成所有高级功能的实卡/模拟器逐像素配对验收。
