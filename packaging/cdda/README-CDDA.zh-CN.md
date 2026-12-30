# KT600 / NV31 音乐 CD 数字播放实验包

`v0.4.13-cdda-audio`，Windows x64 独立 runtime。包含本次 CDDA、VIA AC97 与 Intel HDA 修正；NV31 保持为默认显卡。

## 使用

解压后，`runtime/qemu-system-x86_64.exe` 就是本次更新的 QEMU，无需安装或覆盖其他版本。
自行提供已安装系统的磁盘、合法获得的 NV31 显卡 BIOS，以及 CUE/BIN 或 MDS/MDF 光盘镜像。
默认查找包目录下的 `hdd.vhd`、`AudioCd.mds`（及同目录配套 MDF）和 `runtime/nv31-whpx-fastpost.rom`。
可以通过环境变量直接引用原文件，**无需复制系统磁盘**：

```bat
set "CDDA_DISK=F:\Windows 7 Lite\hdd.vhd"
set "CDDA_IMAGE=F:\ISOs\AudioCd.mds"
set "NV31_VBIOS=F:\Windows 7 Lite\runtime\nv31-whpx-fastpost.rom"
Run-CDDA-Test.cmd
```

- `Run-CDDA-Test.cmd`：板载 VIA AC97，需要客户机内安装 VIA WDM 驱动。
- `Run-CDDA-HDA.cmd`：禁用板载 AC97，改用 Intel ICH6 HDA + 输出编解码器；Windows 7 可使用系统自带驱动。Windows XP 还需要自行提供合适的总线及编解码器驱动。
- 两个入口均支持 `--check`，只验证配置，不启动虚拟机。
- 默认 WHPX、Vulkan、SDL 显示/音频、1 个 vCPU、1 GiB 内存、USB tablet、stdio monitor，网络关闭。
- 系统盘和 NVRAM 均使用 `snapshot=on`；本次运行的客户机写入在退出后丢弃。首次运行若无 `nvram.bin`，会创建空白的 256 KiB NVRAM 文件。不会复制或创建客户机系统盘。
- 可用 `CDDA_DISK_FORMAT` 修改磁盘格式（默认 `vpc`），用 `CDDA_NVRAM` 指定自己的 NVRAM。

客户机中通过 Win+R 执行：

```text
wmplayer /device:AudioCD d:\
```

请按实际盘符调整 `d:`。精简版 Windows 7 中首次可能显示“无光盘”；可先退出 WMP，再重新运行上述命令。
仍未识别时，在 QEMU monitor 中重新插入镜像，路径含空格时加双引号：

```text
eject cd
change cd "F:/ISOs/AudioCd.mds" cdda read-only
```

精简系统的 `ShellHWDetection` 状态可能影响识别；目前不能把首次识别问题完全归因于该服务，也不要求永久修改系统服务。

## 本次更新与验证

- 音频轨 `READ CD` 的 `0xf0` 选择、`READ CD MSF`、跨轨读取、音频能力与介质事件处理；逻辑数据读取遇到音频轨返回正确的轨道模式错误。
- AC97 旧式 SGD 与 DXS 路径兼容，修正 DMA 表交接、描述符停止、播放时钟、FIFO 缓冲与延迟 ISR 续交。
- HDA 环形缓冲满时保留已排队的样本，限制长时间调度延迟后的 DMA 追赶。
- SDL 欠载跟踪；NV31 可选 Vulkan 绘制线程与连续索引合批。默认绘制线程关闭，可用 `set NV31_RENDER_THREAD=on` 实验开启。
- Windows 宿主可用 `set QEMU_WIN32_HIGH_RES_TIMER=1` 实验启用高精度等待，默认关闭。
- 回归日志见包内 `validation/`，构建信息和源码树标识见 `BUILD-INFO.txt` 与 `source/`。
- Windows 7 Lite 中 8 条音轨已抽样验证与原镜像一致；WMP 的数字播放、暂停、恢复及切换曲目已实测。

**已知限制：**WMP 仍可能出现短暂静音；拖动客户机窗口时的卡顿、客户机时钟漂移和 TCG 下的完整播放对照留待后续处理。不能据此认为声音问题已全部解决。
完整源码快照还保留现有 RV350、共享 Vulkan 和打印机实验修改，本次未重新完整验收这些设备；PPPoE 仍是仓库中独立的可选补丁，未编入本包。

## 源码与许可

同一 Release 提供 `qemu-kt600-cdda-audio-source.zip` 和 `qemu-kt600-cdda-audio.patch`。
组合补丁基于 QEMU `f210851c08`，应单独应用，不能与旧版 KT600、Voodoo3、FX5600 组合补丁叠加。
Vulkan 构建需要 Vulkan 1.3 头文件和 `glslc`，可通过 `--disable-nv31-vulkan --disable-rv350-vulkan` 禁用。
源码中的 Git 子模块按 `.gitmodules` 与构建说明获取；固件和依赖来源见 `source/THIRD-PARTY-SOURCES.txt`。

不分发客户机磁盘、系统安装介质、音乐光盘、驱动、专有显卡 ROM 或产品密钥。
这是含 AI 辅助代码的个人实验 Fork，非 QEMU 官方版本，不用于 QEMU 上游贡献。
