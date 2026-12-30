# v0.4.13-cdda-audio 验证记录

源码树：`f69daf05712f89315b31a00689c7ca046f26ee78`，QEMU 基线：`f210851c08`。
Windows x64 QEMU EXE SHA256：`7786dfd6dafd3bd5a9c2f8e9d96a639aa72411b48be9f1f719caea1bc2f144cf`。
发布包直接复制验收构建的 EXE，未 strip 或重新链接。

| 回归范围 | 通过数 |
| --- | ---: |
| IDE CDDA / CD-ROM | 21 |
| VIA AC97 | 5 |
| Intel HDA | 4 |
| NV31 软件渲染 | 22 |
| NV31 Vulkan 绘制线程 | 22 |
| AHCI CD-ROM eject | 1 |
| 合计 | 75 |

测试日志在运行包 `validation/` 中。AC97 测试出现 TCG 不支持 CPUID VME 的提示，不影响结果。
AHCI 本次仅运行光驱换盘测试，未运行提示中提到的大容量 LBA48 测试。

最终 ZIP 在只包含包内 DLL 和 Windows 系统目录的 PATH 下完成以下检查：

- QEMU 与 qemu-img 启动；静音 CUE/BIN 测试夹具解析为 `cdda`。
- 两个启动入口的 `--check` 均通过，未创建 NVRAM。
- TCG + NV31 软件渲染 + AC97 初始化。
- TCG + NV31 Vulkan + SDL 窗口 + AC97 初始化。
- WHPX + NV31 Vulkan 绘制线程 + SDL 窗口 + Intel HDA 初始化，并确认板载 AC97 未出现。
- 包内 manifest 所有 SHA256 均匹配，ZIP CRC 检查通过。
- 组合补丁应用到 `f210851c08` 后，生成的 Git tree 与上述源码树完全一致。

WHPX 初始化仍报告 `Ignoring request for interrupt vector 0` 和
`Failed to set register 00002095, hr=c0350005`；进程继续成功初始化并经 QMP 正常退出。
这是暂停 CPU 的打包初始化检查，不代表完成了新一轮完整客户机播放或 TCG 播放验收。
历史 Windows 7 Lite 实测已验证 8 条音轨抽样、数字播放、暂停、恢复和曲目切换。

拖动客户机窗口的卡顿、WMP 短暂静音与客体时钟漂移仍待处理。
完整快照中的 RV350 和打印机实验修改未在本轮完整重测；PPPoE 为独立补丁，未编入此 EXE。

运行说明和打包/检查脚本位于 [`packaging/cdda/`](../packaging/cdda/)。
