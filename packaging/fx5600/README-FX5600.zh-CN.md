# 实验性移植 FX5600 / NV31

这是 MoeRain C-KT600L 的个人实验版本，参考 86slop 的 FX5600 实现，提供
`nv31-vga`、CPU 光栅化和可选宿主 Vulkan 后端。含 AI 辅助代码，非 QEMU 官方版本，
不用于 QEMU 上游贡献。移植尚不完整，不能视为完整 FX5600 或通用游戏兼容实现。

## 已验证

- 实际 Longhorn 4074 Aero：桌面、窗口、任务栏和侧边栏可显示；用户确认鼠标正常、闪烁消失。
- 修复了 M2MF 写入 PCRTC_START 翻页地址被拦截的问题。
- Vulkan 可读回内存优先选择 HOST_CACHED，改善宿主读取绘制结果的性能。
- XP dxdiag 曾显示 Direct3D 测试全部成功；D3D7 专属画面与 XP 阴影仍需进一步验证。
- CPU、RTX 4060 Laptop、Radeon 780M：NV31 qtest 各 20/20。
- 修复后连续 120 帧采样未检出此前任务栏、侧边栏消失的区域特征。

完整历史记录见源码包 `contrib/nv31-demo/VALIDATION.zh-CN.md`。
固定功能光照、texgen、mipmap、完整裁剪、stencil、部分驱动命令和目标布局仍不完整；
不支持设备迁移。Vulkan 不是整套客户机驱动的宿主原生翻译。
现有 KT600、Voodoo3、RV350 与 SDL 实验修改保留在对应源码快照中，未在本次重新全面验收。

## Windows 运行包

1. 完整解压 ZIP 到可写目录。程序与 DLL 需保留在同一目录。
2. 自备匹配 FX5600 的合法显卡 VBIOS，放到 `firmware/nv31.rom`。
   本机验收使用 Inno3D FX5600 VBIOS；该专有文件不随包提供。
3. 把自己的客户机磁盘放为 `disk.vhd`，或设置环境变量 `NV31_DISK`。
   默认 `NV31_DISK_FORMAT=vpc`；其他格式需相应设置，例如 `qcow2`。
4. 运行 `Run-FX5600.cmd`。保留 `-monitor stdio`，控制台可使用 QEMU monitor。
   Vulkan 默认开启，宿主需安装支持 Vulkan 的显卡驱动；可设 `NV31_RENDERER=off` 使用 CPU。

也可设置 `NV31_VBIOS` 指向其他 VBIOS 路径。追加参数可通过批处理命令行传入，
例如 `Run-FX5600.cmd -cdrom "D:\ISOs\drivers.iso"`。
程序、DLL（含 SDL2 兼容层动态加载的 SDL3）、开源板级固件和 QEMU 数据文件随包提供；Windows 镜像、安装介质、
产品密钥、NVIDIA 驱动及专有显卡 BIOS 均不提供。新建或升级客户机前自行保留磁盘备份。

## 对应源码与构建

`qemu-fx5600-source.zip` 是该二进制对应的完整 QEMU 主源码快照，
另附 `qemu-fx5600-experimental.patch`，基于 QEMU v11.2.0-rc3 的
`f210851c08`。这是包含 KT600、Voodoo3、RV350、SDL 和 NV31 修改的组合补丁；
在干净基线上单独应用，不能再叠加旧版的 qemu-kt600 / qemu-voodoo3 补丁。
QEMU 原有子模块及构建时外部依赖仍需按 `.gitmodules` 和构建说明取得。

在 MSYS2 MINGW64 环境准备 QEMU 构建依赖、Vulkan 1.3 头文件及 `glslc` 后：

```sh
mkdir build && cd build
../configure --target-list=x86_64-softmmu --disable-docs --disable-werror --enable-nv31-vulkan
ninja
```

Vulkan 默认构建为自动探测；需要 `glslc`、GLib GModule 和 Vulkan 头文件。
渲染器运行时动态加载宿主 Vulkan loader。源码许可证见 `COPYING`、`COPYING.LIB`
及各文件 SPDX；运行库许可证见 `licenses/`。构建配置和原始 EXE 校验值见
`BUILD-INFO.txt`，附带运行库与第三方来源记录。
