# 实验性移植 FX5600（NV31）

本次个人实验预发布提供 Windows x64 ZIP Pack、对应 QEMU 主源码快照和组合补丁。
用户已在实际 Longhorn 4074 和 Vista 环境确认 FX5600 Aero 完全可用。
v0.4.12 新增 [Longhorn 3706 独立运行包](../packaging/longhorn3706/README-Longhorn3706.zh-CN.md)，
其完整安装尚待验收，不能由其他系统的 Aero 验收替代。

![Longhorn 4074 Aero 实际运行截图](images/longhorn4074-fx5600.png)

截图来自翻页修复版的实际客户机采样，包含 About Windows、窗口、任务栏和侧边栏。

新增 `nv31-vga` 与 CPU / Vulkan 渲染路径，修正纹理矩阵、索引图像上传、混合、
图元续接等已定位问题；M2MF 现在能向本卡 PCRTC_START 提交翻页。
Vulkan 的 HOST_CACHED 内存选择改善了 CPU 读取绘制结果的性能。
CPU 与两块宿主 GPU 的 NV31 qtest 各 20/20；实际桌面连续 120 帧未检出此前缺失特征。

移植参考 86slop 实现，包含 AI 辅助生成的实验代码；不是官方 QEMU 功能，
不得将该实验代码作为 QEMU 上游贡献。固定功能光照、texgen、mipmap、完整裁剪、
stencil 及部分命令仍不完整，不承诺通用 Direct3D 游戏兼容性。

运行方法及对应源码构建见 [运行包说明](../packaging/fx5600/README-FX5600.zh-CN.md)。
显卡 BIOS、NVIDIA 驱动、客户机磁盘、安装介质及产品密钥均不随包分发。
