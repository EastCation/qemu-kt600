# NOTICE — 来源与使用限制

## AI 辅助内容声明

本仓库中的补丁与文档在开发过程中使用了 **AI 编码助手** 的协助。
QEMU 项目当前的政策（[`docs/devel/code-provenance.rst`](https://gitlab.com/qemu-project/qemu/-/blob/master/docs/devel/code-provenance.rst)）
明确规定：

> QEMU 项目政策是**拒绝任何被认为包含或源自 AI 生成内容的贡献**……
> 该政策不适用于 AI 的其他用途，例如研究 API 或算法、静态分析或调试，
> 只要其输出未被包含在贡献中。

因此：

- **本项目是个人兴趣项目，不是 QEMU 的一部分。**
- **本仓库中的任何代码/补丁都不得提交到 QEMU 上游**（qemu-devel 邮件列表、
  GitLab/GitHub 合并请求等）。QEMU 会拒绝此类贡献。
- 若你希望把这些改动上游化，你必须**自行重写**相关代码，并按照 QEMU 的
  DCO / 来源认证流程承担责任。请勿直接转发本仓库的补丁。
- 本仓库仅用于个人复古系统、驱动实验与学习，按现状提供，不提供任何担保。

## 许可证

### 下游新增实现的版权与署名

本项目新增的 RV350 设备模型、着色器、共享 Vulkan 传输层及配套 RV350
回归测试中的原创部分标注：`Copyright (c) 2027 MoeRain Software Developments`。
此声明仅覆盖本项目新增实现，不替代或移除既有作者的版权、来源及许可证声明。

QEMU Project 提供上游模拟器及基础设施；上游代码继续保留各文件中的原有
权利人声明，遵循对应许可证，不将全部上游代码统一改署为本项目所有。

ATI Technologies Inc. 为 Radeon/RV350 硬件及相关原始资料的来源方之一。
引用寄存器资料或独立实现硬件行为不构成 ATI 对本项目新增代码的版权署名。
如实际采用 ATI 或其他第三方的受版权保护代码，应保留其原有版权和许可条款，
并记录具体来源；添加署名不代表获得专有代码或专利方法的使用许可。
当前新增的 MoeRain 声明不表示本项目获得 ATI 授权或背书。

- QEMU 相关补丁：**GPL-2.0-or-later**（与 QEMU 上游一致）。
- SeaAwardBIOS 相关补丁：遵循
  [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS) 的许可证。
- `bios/bios.bin` 为使用 SeaAwardBIOS 源码构建的固件。

## 第三方代码 — 3dfx Voodoo3

`patches/qemu-voodoo3.patch` 包含第三方代码：

- 原始来源：[Falke3434/QEmu-3Dfx-Voodoo-3-Port](https://github.com/Falke3434/QEmu-3Dfx-Voodoo-3-Port)
- 设备模型源自 [86Box](https://github.com/86Box/86Box) 的 Voodoo3/Banshee 实现
  （作者：Sarah Walker 等）
- 许可证：**GPL-2.0-or-later**（与 QEMU 兼容）

本仓库在该移植的基础上增加了 `voodoo3-vga` 子类型（默认启用 legacy VGA）
以及 `system/vl.c` 中关闭默认 VGA 的挂钩。Voodoo3 的 ROM/BIOS **不随本仓库
或发行包分发**；用户需自行提供合法获得的显卡 BIOS。

## 商标

VIA、KT600、VT8237、Athlon、Windows 等为其各自所有者的商标。本项目与上述
公司无关联。
