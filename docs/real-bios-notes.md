# 真实 H-KT600L BIOS 分析笔记

文件：`Hkt600lv140.bin`（262144 字节，SHA-256 `B09580D9733B87C5B6F075160120CFEE56BAA522C910BF870D481929CD16AEF6`）

## 结构

| 偏移 | 内容 | 说明 |
|------|------|------|
| `0x00016` | `HKT600L.V14` | 主板标识（压缩流中的字面量） |
| `0x133FD` | `awardext.rom` | Award 扩展模块名 |
| `0x1D0BA` | `AWARDEPA.BIN` | EPA 标志模块名 |
| `0x1D2E5` | `awardeyt.rom` | Award 模块名 |
| `0x37400` | `= Award Decompression Bios =` | 解压器（32 位代码） |
| `0x3E000` | `Award BootBlock BIOS v1.0` | 引导块（8 KB） |
| `0x3FFE8` | `6A6LY00GC` | Award BIOS ID（KT600 平台） |
| 模块 | `ACPITBL.BIN`、`AwardBmp.bmp` | ACPI 表、开机 LOGO |

主镜像为 **LZ 压缩**，原始镜像中**没有** `RSDP`/`FACP`/`DSDT`/`APIC`
等 ACPI 签名——它们位于压缩的 `ACPITBL.BIN` 模块内。

## 为什么 QEMU 不能直接启动

引导块（`0x3E000`）负责把 `0x00000–0x373FF` 的压缩镜像解压到影子 RAM，并校验。
本机型的 KT600 北桥是 **i440fx 子类**，影子控制沿用 i440fx 的 PAM（PCI 0x59）；
而真实引导块写的是 **VIA KT600 北桥**自己的寄存器。于是：

1. 影子 RAM 未被按 VIA 方式启用；
2. 解压结果无法落到预期的影子区域；
3. 校验失败 → `BIOS ROM checksum error`。

已排除“单纯校验和字节错误”：分别把文件末尾、`0x1FFFF`、`0x2FFFF`
改成使对应区域 8 位和为 0 的值，现象完全不变。

## 可用作参考的信息

- 板名/版本：`HKT600L.V14`
- Award ID：`6A6LY00GC`
- ACPI 表在 `ACPITBL.BIN` 模块中（若需提取需实现 Award LZ 解压）

这些信息已用于本机型（板名、Award ID、ACPI 结构）的建模参考。
