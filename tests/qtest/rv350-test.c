/*
 * QTest coverage for the RV350 (Radeon 9600 Pro) PCI device, phase 1.
 *
 * The test intentionally uses the PC config-space mechanism (0xcf8/0xcfc) and
 * the guest-visible BARs, not internal QEMU objects.  That keeps the checks
 * focused on the same interface a guest driver sees.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include <glib/gstdio.h>
#include "libqtest.h"
#include "qemu/units.h"
#include "qemu/timer.h"
#include "hw/pci/pci_ids.h"
#include "hw/pci/pci_regs.h"
#include "qobject/qdict.h"

#define RV350_TEST_SLOT         3
#define RV350_TEST_VENDOR       0x1002
#define RV350_TEST_DEVICE       0x4150
#define RV350_TEST_SUBVENDOR    0x1002
#define RV350_TEST_SUBDEVICE    0x0002

#define RV350_TEST_VRAM_BASE    0xe0000000u
#define RV350_TEST_ROM_BASE     0xe8000000u
#define RV350_TEST_MMIO_BASE    0xf0000000u
#define RV350_TEST_IO_BASE      0x0000c000u
#define RV350_TEST_VRAM_SIZE    (128 * MiB)
#define RV350_TEST_MMIO_SIZE    0x00010000u
#define RV350_TEST_IO_SIZE      0x00000100u

#define RV350_REG_MM_INDEX      0x0000
#define RV350_REG_MM_DATA       0x0004
#define RV350_REG_CLOCK_INDEX   0x0008
#define RV350_REG_CLOCK_DATA    0x000c
#define RV350_REG_BIOS_0        0x0010
#define RV350_REG_GEN_INT_CNTL  0x0040
#define RV350_REG_GEN_INT_STAT  0x0044
#define RV350_REG_RBBM_RESET    0x00f0
#define RV350_REG_MEMSIZE       0x00f8
#define RV350_REG_APER0_BASE    0x0100
#define RV350_REG_APER_SIZE     0x0108
#define RV350_REG_SCRATCH_01EC  0x01ec
#define RV350_REG_MEM_CNTL      0x0140
#define RV350_REG_MC_FB_LOCATION 0x0148
#define RV350_REG_MC_STATUS     0x0150
#define RV350_REG_MEM_SDRAM_MODE 0x0158
#define RV350_REG_DISPLAY_BASE  0x023c
#define RV350_REG_CRTC_GEN_CNTL 0x0050
#define RV350_REG_CRTC_STATUS   0x005c
#define RV350_REG_GPIO_VGA_DDC  0x0060
#define RV350_REG_PALETTE_INDEX 0x00b0
#define RV350_REG_PALETTE_DATA  0x00b4
#define RV350_REG_AIC_CNTL      0x01d0
#define RV350_REG_AIC_PT_BASE   0x01d8
#define RV350_REG_AIC_LO_ADDR   0x01dc
#define RV350_REG_AIC_HI_ADDR   0x01e0
#define RV350_REG_MC_IND_INDEX  0x01f8
#define RV350_REG_MC_IND_DATA   0x01fc
#define RV350_REG_CP_RB_BASE    0x0700
#define RV350_REG_CP_RB_CNTL    0x0704
#define RV350_REG_CP_RB_RPTR_ADDR 0x070c
#define RV350_REG_CP_RB_RPTR    0x0710
#define RV350_REG_CP_RB_WPTR    0x0714
#define RV350_REG_CP_RB_RPTR_WR 0x071c
#define RV350_REG_CP_IB_BASE    0x0738
#define RV350_REG_CP_IB_BUFSZ   0x073c
#define RV350_REG_CP_CSQ_CNTL   0x0740
#define RV350_REG_CP_CSQ_MODE   0x0744
#define RV350_REG_CP_CSQ_ADDR   0x07f0
#define RV350_REG_CP_CSQ_DATA   0x07f4
#define RV350_REG_CP_CSQ_STAT   0x07f8
#define RV350_REG_VAP_CNTL_STATUS 0x2140
#define RV350_REG_VAP_VF_CNTL   0x2084
#define RV350_REG_VAP_VF_MAX_VTX_INDX 0x2134
#define RV350_REG_VAP_VTX_SIZE  0x20b4
#define RV350_REG_VAP_OUTPUT_VTX_FMT_0 0x2090
#define RV350_REG_VAP_OUTPUT_VTX_FMT_1 0x2094
#define RV350_REG_VAP_PROG_STREAM_CNTL_0 0x2150
#define RV350_REG_VAP_PROG_STREAM_CNTL_EXT_0 0x21e0
#define RV350_REG_VAP_PVS_UPLOAD_ADDR 0x2200
#define RV350_REG_VAP_PVS_UPLOAD_DATA 0x2208
#define RV350_REG_VAP_PVS_CNTL_1 0x22d0
#define RV350_REG_VAP_PVS_CNTL_2 0x22d4
#define RV350_REG_VAP_VTE_CNTL  0x20b0
#define RV350_REG_RB3D_CBLEND   0x4e04
#define RV350_REG_RB3D_ABLEND   0x4e08
#define RV350_REG_RB3D_COLOR_CHANNEL_MASK 0x4e0c
#define RV350_REG_RB3D_BLEND_COLOR 0x4e10
#define RV350_REG_RB3D_COLOROFFSET0 0x4e28
#define RV350_REG_RB3D_COLORPITCH0 0x4e38
#define RV350_REG_ZB_CNTL       0x4f00
#define RV350_REG_ZB_ZSTENCILCNTL 0x4f04
#define RV350_REG_ZB_STENCILREFMASK 0x4f08
#define RV350_REG_ZB_FORMAT     0x4f10
#define RV350_REG_ZB_DEPTHOFFSET 0x4f20
#define RV350_REG_ZB_DEPTHPITCH 0x4f24
#define RV350_REG_TX_ENABLE     0x4104
#define RV350_REG_TX_FILTER0_0  0x4400
#define RV350_REG_TX_FILTER1_0  0x4440
#define RV350_REG_TX_SIZE_0     0x4480
#define RV350_REG_TX_FORMAT_0   0x44c0
#define RV350_REG_TX_PITCH_0    0x4500
#define RV350_REG_TX_OFFSET_0   0x4540
#define RV350_REG_US_CONFIG     0x4600
#define RV350_REG_US_PIXSIZE    0x4604
#define RV350_REG_US_CODE_OFFSET 0x4608
#define RV350_REG_US_CODE_ADDR_0 0x4610
#define RV350_REG_US_TEX_INST_0 0x4620
#define RV350_REG_US_OUT_FMT_0  0x46a4
#define RV350_REG_US_ALU_RGB_ADDR_0 0x46c0
#define RV350_REG_US_ALU_ALPHA_ADDR_0 0x47c0
#define RV350_REG_US_ALU_RGB_INST_0 0x48c0
#define RV350_REG_US_ALU_ALPHA_INST_0 0x49c0
#define RV350_REG_PFS_PARAM_0   0x4c00
#define RV350_REG_SC_SCISSORS_TL 0x43e0
#define RV350_REG_SC_SCISSORS_BR 0x43e4
#define RV350_REG_RE_SHADE_MODEL 0x4278
#define RV350_REG_SU_CULL_MODE  0x42b8
#define RV350_REG_RS_COUNT      0x4300
#define RV350_REG_RS_INST_COUNT 0x4304
#define RV350_REG_RS_IP_0       0x4310
#define RV350_REG_RS_INST_0     0x4330
#define RV350_REG_SE_VPORT_XSCALE 0x1d98
#define RV350_REG_SE_VPORT_XOFFSET 0x1d9c
#define RV350_REG_SE_VPORT_YSCALE 0x1da0
#define RV350_REG_SE_VPORT_YOFFSET 0x1da4
#define RV350_REG_SE_VPORT_ZSCALE 0x1da8
#define RV350_REG_SE_VPORT_ZOFFSET 0x1dac
#define RV350_REG_CRTC_H_TOTAL  0x0200
#define RV350_REG_CRTC_V_TOTAL  0x0208
#define RV350_REG_CRTC_OFFSET   0x0224
#define RV350_REG_CRTC_OFFSET_CNTL 0x0228
#define RV350_REG_CRTC_PITCH    0x022c
#define RV350_REG_CRTC2_H_TOTAL 0x0300
#define RV350_REG_CRTC2_V_TOTAL 0x0308
#define RV350_REG_CRTC2_OFFSET  0x0324
#define RV350_REG_CRTC2_PITCH   0x032c
#define RV350_REG_CRTC2_GEN_CNTL 0x03f8
#define RV350_REG_CUR_OFFSET    0x0260
#define RV350_REG_CUR_POSN      0x0264
#define RV350_REG_CUR_OFF       0x0268
#define RV350_REG_CUR_CLR0      0x026c
#define RV350_REG_CUR_CLR1      0x0270
#define RV350_REG_RBBM_STATUS   0x0e40
#define RV350_REG_PCI_MIRROR    0x0f00

#define RV350_REG_DST_OFFSET    0x1404
#define RV350_REG_DST_PITCH     0x1408
#define RV350_REG_DST_WIDTH     0x140c
#define RV350_REG_DST_HEIGHT    0x1410
#define RV350_REG_DST_X         0x141c
#define RV350_REG_DST_Y         0x1420
#define RV350_REG_DST_PITCH_OFFSET 0x142c
#define RV350_REG_DST_Y_X       0x1438
#define RV350_REG_DST_HEIGHT_WIDTH 0x143c
#define RV350_REG_DP_GUI_MASTER_CNTL 0x146c
#define RV350_REG_DP_BRUSH_FRGD_CLR 0x147c
#define RV350_REG_DST_WIDTH_X   0x1588
#define RV350_REG_DST_WIDTH_HEIGHT 0x1598
#define RV350_REG_SRC_OFFSET    0x15ac
#define RV350_REG_SRC_PITCH     0x15b0
#define RV350_REG_SRC_X         0x1414
#define RV350_REG_SRC_Y         0x1418
#define RV350_REG_SRC_PITCH_OFFSET 0x1428
#define RV350_REG_SRC_Y_X       0x1434
#define RV350_REG_SC_LEFT       0x1640
#define RV350_REG_SC_RIGHT      0x1644
#define RV350_REG_SC_TOP        0x1648
#define RV350_REG_SC_BOTTOM     0x164c
#define RV350_REG_DP_CNTL       0x16c0
#define RV350_REG_DP_WRITE_MASK 0x16cc
#define RV350_REG_DEFAULT_OFFSET 0x16e0
#define RV350_REG_DEFAULT_PITCH 0x16e4

#define RV350_GMC_SRC_PITCH_OFFSET_CNTL (1u << 0)
#define RV350_GMC_DST_PITCH_OFFSET_CNTL (1u << 1)
#define RV350_GMC_SRC_DATATYPE_COLOR    (3u << 12)
#define RV350_GMC_SRC_SOURCE_MEMORY     (2u << 24)
#define RV350_GMC_BRUSH_MASK            (0xfu << 4)
#define RV350_GMC_BRUSH_SOLID_COLOR     (13u << 4)
#define RV350_GMC_BRUSH_NONE            (15u << 4)
#define RV350_GMC_3D_FCN_EN             (1u << 27)
#define RV350_GMC_WR_MSK_DIS            (1u << 30)

#define RV350_2D_ROP_BLACKNESS  0x00
#define RV350_2D_ROP_SRCCOPY    0xcc
#define RV350_2D_ROP_PATCOPY    0xf0
#define RV350_2D_ROP_WHITENESS  0xff

#define RV350_DP_X_LEFT_TO_RIGHT (1u << 0)
#define RV350_DP_Y_TOP_TO_BOTTOM (1u << 1)

#define RV350_RBBM_FIFOCNT_MASK 0x7f
#define RV350_RBBM_IDLE_FIFO    64

#define RV350_MC_STATUS_READY   0x3u
#define RV350_MC_STATUS_IDLE    (1u << 4)

#define RV350_CRTC_EN           (1u << 25)
#define RV350_CRTC_EXT_DISP_EN  (1u << 24)
#define RV350_CRTC_PIX_WIDTH_8BPP  (2u << 8)
#define RV350_CRTC_PIX_WIDTH_15BPP (3u << 8)
#define RV350_CRTC_PIX_WIDTH_16BPP (4u << 8)
#define RV350_CRTC_PIX_WIDTH_24BPP (5u << 8)
#define RV350_CRTC_PIX_WIDTH_32BPP (6u << 8)
#define RV350_CRTC_CUR_EN       (1u << 16)

#define RV350_PLL_WR_EN         (1u << 7)
#define RV350_PLL_ATOMIC_W      (1u << 15)
#define RV350_MC_IND_WR_EN      (1u << 8)
#define RV350_GEN_VBLANK_STAT   (1u << 0)
#define RV350_CRTC_VBLANK_CUR   (1u << 0)

/*
 * Large framebuffer uploads are split up: a single multi-megabyte qtest
 * command fails with EPIPE on Windows AF_UNIX sockets.
 */
static void rv350_memwrite(QTestState *qts, uint64_t addr, const void *data,
                           size_t size)
{
    const uint8_t *p = data;

    while (size) {
        size_t chunk = MIN(size, 16 * 1024);

        qtest_memwrite(qts, addr, p, chunk);
        addr += chunk;
        p += chunk;
        size -= chunk;
    }
}

static uint32_t rv350_cfg_readl(QTestState *qts, uint8_t offset)
{
    g_assert_cmpint(offset & 3, ==, 0);
    qtest_outl(qts, 0x0cf8, 0x80000000u |
                              (RV350_TEST_SLOT << 11) |
                              (offset & 0xfc));
    return qtest_inl(qts, 0x0cfc);
}

static uint16_t rv350_cfg_readw(QTestState *qts, uint8_t offset)
{
    uint32_t value = rv350_cfg_readl(qts, offset & ~3);
    return (value >> ((offset & 3) * 8)) & 0xffff;
}

static uint8_t rv350_cfg_readb(QTestState *qts, uint8_t offset)
{
    uint32_t value = rv350_cfg_readl(qts, offset & ~3);
    return (value >> ((offset & 3) * 8)) & 0xff;
}

static void rv350_cfg_writel(QTestState *qts, uint8_t offset, uint32_t value)
{
    g_assert_cmpint(offset & 3, ==, 0);
    qtest_outl(qts, 0x0cf8, 0x80000000u |
                              (RV350_TEST_SLOT << 11) |
                              (offset & 0xfc));
    qtest_outl(qts, 0x0cfc, value);
}

static void rv350_cfg_writew(QTestState *qts, uint8_t offset, uint16_t value)
{
    uint32_t old = rv350_cfg_readl(qts, offset & ~3);
    unsigned shift = (offset & 3) * 8;
    uint32_t merged = (old & ~(0xffffu << shift)) |
                      ((uint32_t)value << shift);

    rv350_cfg_writel(qts, offset & ~3, merged);
}

static uint32_t rv350_bar_size(QTestState *qts, int bar)
{
    uint8_t offset = PCI_BASE_ADDRESS_0 + bar * 4;
    uint32_t original = rv350_cfg_readl(qts, offset);
    uint32_t mask;
    uint32_t size_mask;

    rv350_cfg_writel(qts, offset, 0xffffffffu);
    mask = rv350_cfg_readl(qts, offset);
    rv350_cfg_writel(qts, offset, original);

    /*
     * I/O BARs use bits 1:0 as flags, memory BARs use bits 3:0.  A 32-bit
     * memory BAR is what the RV350 uses for BAR0 and BAR2.
     */
    size_mask = (bar == 1) ? (mask & ~0x3u) : (mask & ~0xfu);
    return (~size_mask) + 1;
}

static void rv350_map_bars(QTestState *qts)
{
    rv350_cfg_writel(qts, PCI_BASE_ADDRESS_0, RV350_TEST_VRAM_BASE);
    rv350_cfg_writel(qts, PCI_BASE_ADDRESS_2, RV350_TEST_MMIO_BASE);
    rv350_cfg_writew(qts, PCI_COMMAND,
                     PCI_COMMAND_IO | PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER);

    g_assert_cmphex(rv350_cfg_readl(qts, PCI_BASE_ADDRESS_0) & ~0xfu,
                    ==, RV350_TEST_VRAM_BASE);
    g_assert_cmphex(rv350_cfg_readl(qts, PCI_BASE_ADDRESS_2) & ~0xfu,
                    ==, RV350_TEST_MMIO_BASE);
}

static void rv350_map_io_bar(QTestState *qts)
{
    rv350_cfg_writel(qts, PCI_BASE_ADDRESS_1, RV350_TEST_IO_BASE);
    g_assert_cmphex(rv350_cfg_readl(qts, PCI_BASE_ADDRESS_1) & ~0x3u, ==,
                    RV350_TEST_IO_BASE);
}

static QTestState *rv350_test_start(void)
{
    QTestState *qts;

    qts = qtest_init("-machine pc -vga none -device rv350-vga,addr=03.0");

    g_assert_cmphex(rv350_cfg_readw(qts, PCI_VENDOR_ID), ==,
                    RV350_TEST_VENDOR);
    g_assert_cmphex(rv350_cfg_readw(qts, PCI_DEVICE_ID), ==,
                    RV350_TEST_DEVICE);

    rv350_map_bars(qts);
    return qts;
}

static void test_pci_config(void)
{
    QTestState *qts = rv350_test_start();

    g_assert_cmphex(rv350_cfg_readw(qts, PCI_VENDOR_ID), ==, 0x1002);
    g_assert_cmphex(rv350_cfg_readw(qts, PCI_DEVICE_ID), ==, 0x4150);
    g_assert_cmphex(rv350_cfg_readw(qts, PCI_CLASS_DEVICE), ==,
                    PCI_CLASS_DISPLAY_VGA);
    g_assert_cmphex(rv350_cfg_readb(qts, PCI_REVISION_ID), ==, 0x00);
    g_assert_cmphex(rv350_cfg_readb(qts, PCI_HEADER_TYPE), ==, 0x00);
    g_assert_cmphex(rv350_cfg_readw(qts, PCI_SUBSYSTEM_VENDOR_ID), ==,
                    0x1002);
    g_assert_cmphex(rv350_cfg_readw(qts, PCI_SUBSYSTEM_ID), ==, 0x0002);
    g_assert_cmphex(rv350_cfg_readb(qts, PCI_INTERRUPT_PIN), ==, 1);
    g_assert_cmphex(rv350_cfg_readw(qts, PCI_COMMAND) & PCI_COMMAND_IO,
                    ==, PCI_COMMAND_IO);
    g_assert_cmphex(rv350_cfg_readw(qts, PCI_COMMAND) & PCI_COMMAND_MEMORY,
                    ==, PCI_COMMAND_MEMORY);
    g_assert_cmphex(rv350_cfg_readw(qts, PCI_COMMAND) & PCI_COMMAND_MASTER,
                    ==, PCI_COMMAND_MASTER);
    g_assert_cmphex(rv350_cfg_readl(qts, PCI_BASE_ADDRESS_0) & ~0xfu,
                    ==, RV350_TEST_VRAM_BASE);
    g_assert_cmphex(rv350_cfg_readl(qts, PCI_BASE_ADDRESS_1) & ~0x3u,
                    ==, 0);
    g_assert_cmphex(rv350_cfg_readl(qts, PCI_BASE_ADDRESS_2) & ~0xfu,
                    ==, RV350_TEST_MMIO_BASE);

    qtest_quit(qts);
}

static void test_pci_config_readonly(void)
{
    QTestState *qts = rv350_test_start();

    /* Vendor/device/revision are hard identity fields, not guest state. */
    rv350_cfg_writel(qts, PCI_VENDOR_ID, 0xffffffff);
    g_assert_cmphex(rv350_cfg_readl(qts, PCI_VENDOR_ID), ==, 0x41501002);
    rv350_cfg_writew(qts, PCI_COMMAND, 0);
    g_assert_cmphex(rv350_cfg_readw(qts, PCI_COMMAND), ==, 0);
    rv350_cfg_writew(qts, PCI_COMMAND,
                     PCI_COMMAND_IO | PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER);
    g_assert_cmphex(rv350_cfg_readw(qts, PCI_COMMAND),
                    ==, PCI_COMMAND_IO | PCI_COMMAND_MEMORY |
                        PCI_COMMAND_MASTER);

    qtest_quit(qts);
}

static void test_io_bar_alias(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t io = RV350_TEST_IO_BASE;
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    rv350_map_io_bar(qts);

    /*
     * BAR1 is the 256-byte I/O alias of the first MMIO dwords.  Exercise
     * 32-bit and byte accesses, then prove MM_DATA reaches VRAM through the
     * I/O path as well.
     */
    qtest_outl(qts, io + RV350_REG_BIOS_0, 0x12345678);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_BIOS_0), ==,
                    0x12345678);

    qtest_outb(qts, io + RV350_REG_BIOS_0 + 1, 0xaa);
    g_assert_cmphex(qtest_readb(qts, mmio + RV350_REG_BIOS_0 + 1), ==, 0xaa);

    qtest_outl(qts, io + RV350_REG_GEN_INT_CNTL, 0x00000001);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_GEN_INT_CNTL), ==,
                    0x00000001);

    qtest_outl(qts, io + RV350_REG_MM_INDEX, 0x80000100);
    qtest_outl(qts, io + RV350_REG_MM_DATA, 0x55667788);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_VRAM_BASE + 0x100), ==,
                    0x55667788);

    qtest_quit(qts);
}

static void test_access_logging(void)
{
#ifdef _WIN32
    g_test_skip("POSIX qemu log path test");
#else
    g_autofree char *path = g_strdup_printf("/tmp/rv350-access-%" PRId64 ".log",
                                            g_get_monotonic_time());
    g_autofree char *quoted = g_shell_quote(path);
    QTestState *qts;
    g_autofree char *log = NULL;
    gsize log_len = 0;

    qts = qtest_initf("-machine pc -vga none "
                      "-device rv350-vga,addr=03.0,x-debug=on "
                      "-d unimp,guest_errors -D %s", quoted);
    rv350_map_bars(qts);
    qtest_readl(qts, RV350_TEST_MMIO_BASE + RV350_REG_BIOS_0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_BIOS_0, 0x12345678);
    qtest_readl(qts, RV350_TEST_MMIO_BASE + RV350_REG_MC_STATUS);
    qtest_quit(qts);

    g_assert_true(g_file_get_contents(path, &log, &log_len, NULL));
    g_assert_cmpuint(log_len, >, 0);
    g_assert_nonnull(strstr(log, "rv350["));
    g_assert_nonnull(strstr(log, "BIOS_SCRATCH"));
    g_assert_nonnull(strstr(log, "MC_STATUS"));
    g_assert_nonnull(strstr(log, "pc=0x"));
    g_unlink(path);
#endif
}

static void test_bar_sizes(void)
{
    QTestState *qts = rv350_test_start();

    g_assert_cmpuint(rv350_bar_size(qts, 0), ==, RV350_TEST_VRAM_SIZE);
    g_assert_cmpuint(rv350_bar_size(qts, 1), ==, RV350_TEST_IO_SIZE);
    g_assert_cmpuint(rv350_bar_size(qts, 2), ==, RV350_TEST_MMIO_SIZE);

    qtest_quit(qts);
}

static void test_mmio_identity_and_scratch(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_MEMSIZE), ==,
                    RV350_TEST_VRAM_SIZE);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_APER_SIZE), ==,
                    RV350_TEST_VRAM_SIZE);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_APER0_BASE), ==,
                    RV350_TEST_VRAM_BASE);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_MC_FB_LOCATION), ==,
                    0xe7ffe000);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DISPLAY_BASE), ==,
                    RV350_TEST_VRAM_BASE);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_MC_STATUS) &
                    RV350_MC_STATUS_IDLE, ==, RV350_MC_STATUS_IDLE);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_MEM_CNTL) & 0x3, ==,
                    0x1);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_RBBM_STATUS) &
                    RV350_RBBM_FIFOCNT_MASK, ==, RV350_RBBM_IDLE_FIFO);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_RBBM_STATUS) &
                    (1u << 31), ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x0790) & 0x1f, ==, 2);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x07b0) & 0x1f, ==, 8);

    qtest_writel(qts, mmio + RV350_REG_BIOS_0, 0x12345678);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_BIOS_0), ==,
                    0x12345678);

    /* Catalyst writes this control register and checks the readback. */
    qtest_writel(qts, mmio + RV350_REG_SCRATCH_01EC, 0x4000797c);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_SCRATCH_01EC), ==,
                    0x4000797c);

    qtest_writel(qts, mmio + RV350_REG_GEN_INT_CNTL, 0x00000001);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_GEN_INT_CNTL), ==,
                    0x00000001);

    qtest_writel(qts, mmio + RV350_REG_RBBM_RESET, 0x00000001);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_RBBM_RESET), ==,
                    0x00000001);

    /* The PCI config mirror is read-only and returns live config space. */
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_PCI_MIRROR), ==,
                    0x41501002);
    qtest_writel(qts, mmio + RV350_REG_PCI_MIRROR, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_PCI_MIRROR), ==,
                    0x41501002);

    /* CONFIG_MEMSIZE is a read-only VRAM-size register. */
    qtest_writel(qts, mmio + RV350_REG_MEMSIZE, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_MEMSIZE), ==,
                    RV350_TEST_VRAM_SIZE);

    qtest_quit(qts);
}

static void test_vram_read_write(void)
{
    QTestState *qts = rv350_test_start();
    static const uint8_t pattern[16] = {
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
        0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
    };
    uint8_t result[16];
    const uint64_t last = RV350_TEST_VRAM_BASE + RV350_TEST_VRAM_SIZE - 16;

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, pattern, sizeof(pattern));
    memset(result, 0, sizeof(result));
    qtest_memread(qts, RV350_TEST_VRAM_BASE, result, sizeof(result));
    g_assert_true(memcmp(pattern, result, sizeof(pattern)) == 0);

    rv350_memwrite(qts, last, pattern, sizeof(pattern));
    memset(result, 0, sizeof(result));
    qtest_memread(qts, last, result, sizeof(result));
    g_assert_true(memcmp(pattern, result, sizeof(pattern)) == 0);

    qtest_quit(qts);
}

static void rv350_check_screendump_at(QTestState *qts, const char *path,
                                      int width, int height, int x, int y,
                                      uint8_t r, uint8_t g, uint8_t b)
{
    QDict *resp;
    QDict *args = qdict_new();
    gchar *ppm = NULL;
    gsize ppm_len = 0;
    int ppm_width = 0, ppm_height = 0, ppm_max = 0, header_len = 0;
    const uint8_t *pixels;
    const uint8_t *pixel;

    g_unlink(path);
    qdict_put_str(args, "filename", path);
    resp = qtest_qmp(qts, "{'execute': 'screendump', 'arguments': %p}",
                     args);
    g_assert_false(qdict_haskey(resp, "error"));
    qobject_unref(resp);

    g_assert_true(g_file_get_contents(path, &ppm, &ppm_len, NULL));
    g_assert_cmpuint(ppm_len, >, 32);
    g_assert_cmpint(sscanf(ppm, "P6\n%d %d\n%d\n%n",
                           &ppm_width, &ppm_height, &ppm_max,
                           &header_len), ==, 3);
    g_assert_cmpint(ppm_width, ==, width);
    g_assert_cmpint(ppm_height, ==, height);
    g_assert_cmpint(ppm_max, ==, 255);
    g_assert_cmpint(x, >=, 0);
    g_assert_cmpint(y, >=, 0);
    g_assert_cmpint(x, <, width);
    g_assert_cmpint(y, <, height);

    pixels = (const uint8_t *)ppm + header_len;
    pixel = pixels + (y * width + x) * 3;
    g_assert_cmphex(pixel[0], ==, r);
    g_assert_cmphex(pixel[1], ==, g);
    g_assert_cmphex(pixel[2], ==, b);

    g_free(ppm);
    g_unlink(path);
}

static void rv350_check_screendump(QTestState *qts, const char *path,
                                   int width, int height,
                                   uint8_t r, uint8_t g, uint8_t b)
{
    rv350_check_screendump_at(qts, path, width, height,
                              width / 2, height / 2, r, g, b);
}

static uint32_t rv350_ddc_set(QTestState *qts, bool sda_out, bool sda,
                              bool scl_out, bool scl)
{
    uint32_t value = 0;

    if (sda_out) {
        value |= 1u << 16;
        value |= sda ? 1 : 0;
    }
    if (scl_out) {
        value |= 1u << 17;
        value |= scl ? 2 : 0;
    }
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_GPIO_VGA_DDC, value);
    return qtest_readl(qts, RV350_TEST_MMIO_BASE + RV350_REG_GPIO_VGA_DDC);
}

static bool rv350_ddc_read_sda(QTestState *qts)
{
    return !!(rv350_ddc_set(qts, false, true, true, true) & (1u << 8));
}

static void rv350_ddc_start(QTestState *qts)
{
    rv350_ddc_set(qts, false, true, false, true);
    rv350_ddc_set(qts, true, false, false, true);
    rv350_ddc_set(qts, true, false, true, false);
}

static void rv350_ddc_stop(QTestState *qts)
{
    rv350_ddc_set(qts, true, false, true, false);
    rv350_ddc_set(qts, true, false, true, true);
    rv350_ddc_set(qts, false, true, false, true);
}

static bool rv350_ddc_write_byte(QTestState *qts, uint8_t byte)
{
    int i;
    bool ack;

    for (i = 7; i >= 0; i--) {
        rv350_ddc_set(qts, true, !!(byte & (1u << i)),
                      true, false);
        rv350_ddc_set(qts, true, !!(byte & (1u << i)),
                      true, true);
        rv350_ddc_set(qts, true, !!(byte & (1u << i)),
                      true, false);
    }

    rv350_ddc_set(qts, false, true, true, false);
    rv350_ddc_set(qts, false, true, true, true);
    ack = !rv350_ddc_read_sda(qts);
    rv350_ddc_set(qts, false, true, true, false);
    return ack;
}

static uint8_t rv350_ddc_read_byte(QTestState *qts)
{
    uint8_t byte = 0;
    int i;

    rv350_ddc_set(qts, false, true, true, false);
    for (i = 7; i >= 0; i--) {
        rv350_ddc_set(qts, false, true, true, true);
        byte |= rv350_ddc_read_sda(qts) ? (1u << i) : 0;
        rv350_ddc_set(qts, false, true, true, false);
    }
    return byte;
}

static void rv350_ddc_send_ack(QTestState *qts, bool ack)
{
    rv350_ddc_set(qts, true, !ack, true, false);
    rv350_ddc_set(qts, true, !ack, true, true);
    rv350_ddc_set(qts, true, !ack, true, false);
}

static void test_ddc_edid(void)
{
    QTestState *qts = rv350_test_start();
    uint8_t edid[8];
    int i;

    rv350_ddc_set(qts, false, true, false, true);

    rv350_ddc_start(qts);
    g_assert_true(rv350_ddc_write_byte(qts, 0xa0));
    g_assert_true(rv350_ddc_write_byte(qts, 0x00));

    rv350_ddc_start(qts);
    g_assert_true(rv350_ddc_write_byte(qts, 0xa1));

    for (i = 0; i < 8; i++) {
        edid[i] = rv350_ddc_read_byte(qts);
        rv350_ddc_send_ack(qts, i != 7);
    }
    rv350_ddc_stop(qts);

    g_assert_cmphex(edid[0], ==, 0x00);
    for (i = 1; i < 7; i++) {
        g_assert_cmphex(edid[i], ==, 0xff);
    }
    g_assert_cmphex(edid[7], ==, 0x00);

    qtest_quit(qts);
}

static void rv350_pll_write(QTestState *qts, uint32_t index, uint32_t value)
{
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CLOCK_INDEX,
                 index | RV350_PLL_WR_EN);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CLOCK_DATA, value);
}

static uint32_t rv350_pll_read(QTestState *qts, uint32_t index)
{
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CLOCK_INDEX, index);
    return qtest_readl(qts, RV350_TEST_MMIO_BASE + RV350_REG_CLOCK_DATA);
}

static void rv350_config_crtc(QTestState *qts, uint32_t pix_width,
                              uint32_t offset, uint32_t pitch_pixels)
{
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    qtest_writel(qts, mmio + RV350_REG_CRTC_H_TOTAL,
                 ((640 / 8 - 1) << 16) | (800 / 8 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_V_TOTAL,
                 ((480 - 1) << 16) | (525 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_PITCH, pitch_pixels / 8);
    qtest_writel(qts, mmio + RV350_REG_CRTC_OFFSET, offset);
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN | pix_width);
}

static void test_display_scanout_32bpp(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const int width = 640;
    const int height = 480;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump32.ppm", NULL);
    size_t i;

    for (i = 0; i < fb_size / 4; i++) {
        /*
         * PIXMAN_LE_x8r8g8b8: memory bytes are B, G, R, X.  The resulting
         * PPM pixel is red.
         */
        fb[i] = 0x00ff0000;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    qtest_writel(qts, mmio + RV350_REG_CRTC_H_TOTAL,
                 ((640 / 8 - 1) << 16) | (800 / 8 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_V_TOTAL,
                 ((480 - 1) << 16) | (525 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_PITCH, 640 / 8);
    qtest_writel(qts, mmio + RV350_REG_CRTC_OFFSET, 0);
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN |
                 RV350_CRTC_PIX_WIDTH_32BPP);

    rv350_check_screendump(qts, path, width, height, 0xff, 0x00, 0x00);

    g_free(path);
    qtest_quit(qts);
}

static void test_display_scanout_32bpp_tiled(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const int width = 640;
    const int height = 480;
    const uint32_t pitch = width * 4;
    const size_t fb_size = (size_t)width * height * 4;
    const uint32_t x = 65;
    const uint32_t y = 9;
    const size_t tile_bytes = 64 * 8 * 4;
    const size_t tile_row = (size_t)(y / 8) * pitch * 8;
    const size_t tile_column = (size_t)(x / 64) * tile_bytes;
    const size_t in_tile = (y & 7) * (64 * 4) + (x & 63) * 4;
    const size_t blue_offset = tile_row + tile_column + in_tile;
    uint32_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump32-tiled.ppm", NULL);
    size_t i;

    for (i = 0; i < fb_size / 4; i++) {
        fb[i] = 0x00ff0000;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    fb = g_malloc(fb_size);
    memset(fb, 0, fb_size);
    fb[0] = 0x000000ff;
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + blue_offset, fb, 4);
    g_free(fb);

    qtest_writel(qts, mmio + RV350_REG_CRTC_H_TOTAL,
                 ((640 / 8 - 1) << 16) | (800 / 8 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_V_TOTAL,
                 ((480 - 1) << 16) | (525 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_PITCH, 640 / 8);
    qtest_writel(qts, mmio + RV350_REG_CRTC_OFFSET, 0);
    qtest_writel(qts, mmio + RV350_REG_CRTC_OFFSET_CNTL, 0x00008000);
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN |
                 RV350_CRTC_PIX_WIDTH_32BPP);

    rv350_check_screendump_at(qts, path, width, height, x, y,
                              0x00, 0x00, 0xff);
    rv350_check_screendump_at(qts, path, width, height, 1, 1,
                              0xff, 0x00, 0x00);

    g_free(path);
    qtest_quit(qts);
}

static void test_display_scanout_16bpp_microtiled(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint32_t pitch = 1280;
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump16-microtiled.ppm", NULL);

    /* Macro tile (1, 1), micro tile (1, 1), lower row, second pixel. */
    qtest_writew(qts, RV350_TEST_VRAM_BASE + 16 * pitch + 2048 +
                 256 + 32 + 16 + 2, 0x07e0);
    qtest_writel(qts, mmio + RV350_REG_CRTC_H_TOTAL,
                 ((640 / 8 - 1) << 16) | (800 / 8 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_V_TOTAL,
                 ((480 - 1) << 16) | (525 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_PITCH, 640 / 8);
    qtest_writel(qts, mmio + RV350_REG_CRTC_OFFSET, 0);
    qtest_writel(qts, mmio + RV350_REG_CRTC_OFFSET_CNTL, 0x0000a000);
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN |
                 RV350_CRTC_PIX_WIDTH_16BPP);

    rv350_check_screendump_at(qts, path, 640, 480, 73, 19, 0, 255, 0);
    rv350_check_screendump_at(qts, path, 640, 480, 72, 19, 0, 0, 0);
    qtest_writel(qts, mmio + RV350_REG_CRTC_OFFSET_CNTL, 0x00008000);
    rv350_check_screendump_at(qts, path, 640, 480, 73, 19, 0, 0, 0);
    qtest_writel(qts, mmio + RV350_REG_CRTC_OFFSET_CNTL, 0x0000a000);
    rv350_check_screendump_at(qts, path, 640, 480, 73, 19, 0, 255, 0);

    g_free(path);
    qtest_quit(qts);
}

static void test_scratch_writeback(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint64_t wb = RV350_TEST_VRAM_BASE + 0x1000;

    qtest_writel(qts, wb + 8, 0xdeadbeef);
    qtest_writel(qts, wb + 12, 0xdeadbeef);
    qtest_writel(qts, mmio + 0x0774, wb);
    qtest_writel(qts, mmio + 0x0770, 1u << 2);
    qtest_writel(qts, mmio + 0x15e8, 0x12345678);
    qtest_writel(qts, mmio + 0x15ec, 0x9abcdef0);

    g_assert_cmphex(qtest_readl(qts, mmio + 0x15e8), ==, 0x12345678);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x15ec), ==, 0x9abcdef0);
    g_assert_cmphex(qtest_readl(qts, wb + 8), ==, 0x12345678);
    /* Register 3 is masked, so its memory copy must stay untouched. */
    g_assert_cmphex(qtest_readl(qts, wb + 12), ==, 0xdeadbeef);

    /* Linux PCI writeback uses a physical bus address outside the GART. */
    qtest_writel(qts, mmio + RV350_REG_AIC_PT_BASE, 0x200000);
    qtest_writel(qts, mmio + RV350_REG_AIC_LO_ADDR, 0xe8000000);
    qtest_writel(qts, mmio + RV350_REG_AIC_HI_ADDR, 0xe8000fff);
    qtest_writel(qts, mmio + RV350_REG_AIC_CNTL, 1);
    qtest_writel(qts, 0x300008, 0xdeadbeef);
    qtest_writel(qts, 0x30000c, 0xdeadbeef);
    qtest_writel(qts, mmio + 0x0774, 0x300000);
    qtest_writel(qts, mmio + 0x15e8, 0x12345678);
    qtest_writel(qts, mmio + 0x15ec, 0x9abcdef0);
    {
        uint8_t raw[4];
        static const uint8_t expected[] = { 0x78, 0x56, 0x34, 0x12 };

        qtest_memread(qts, 0x300008, raw, sizeof(raw));
        g_assert_cmpmem(raw, sizeof(raw), expected, sizeof(expected));
    }
    g_assert_cmphex(qtest_readl(qts, 0x30000c), ==, 0xdeadbeef);
    qtest_quit(qts);
}

static void test_dma_gui(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint64_t vram = RV350_TEST_VRAM_BASE;
    const uint32_t table[] = {
        vram + 0x2000, vram + 0x3000, 8, 0,
        vram + 0x2010, vram + 0x3010, 0x80000004u, 0,
        /* Must not run: it follows the end-of-list descriptor. */
        vram + 0x2000, vram + 0x3020, 0x80000004u, 0,
    };

    qtest_writel(qts, vram + 0x2000, 0x11111111);
    qtest_writel(qts, vram + 0x2004, 0x22222222);
    qtest_writel(qts, vram + 0x2010, 0x33333333);
    qtest_writel(qts, vram + 0x3020, 0);
    rv350_memwrite(qts, vram + 0x1000, table, sizeof(table));
    qtest_writel(qts, mmio + 0x0780, (vram + 0x1000) | 1);

    g_assert_cmphex(qtest_readl(qts, vram + 0x3000), ==, 0x11111111);
    g_assert_cmphex(qtest_readl(qts, vram + 0x3004), ==, 0x22222222);
    g_assert_cmphex(qtest_readl(qts, vram + 0x3010), ==, 0x33333333);
    g_assert_cmphex(qtest_readl(qts, vram + 0x3020), ==, 0);
    qtest_quit(qts);
}

/* The exact register sequence of the Catalyst bus self-test. */
static void test_2d_datatype_alias(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint64_t vram = RV350_TEST_VRAM_BASE;
    const uint32_t pitch = (256 / 64) << 22;
    int i;

    for (i = 0; i < 32; i++) {
        qtest_writel(qts, vram + 0x10000 + i * 4, 0x01020300 + i);
        qtest_writel(qts, vram + 0x20000 + i * 4, 0);
    }
    qtest_writel(qts, mmio + 0x16ec, 0);
    qtest_writel(qts, mmio + 0x16f0, (1 << 16) | 16);
    qtest_writel(qts, mmio + 0x1428, pitch | ((vram + 0x10000) >> 10));
    qtest_writel(qts, mmio + 0x142c, pitch | ((vram + 0x20000) >> 10));
    qtest_writel(qts, mmio + 0x146c, 0x52cc06df);
    qtest_writel(qts, mmio + 0x16d0, 0x80008000);
    qtest_writel(qts, mmio + 0x16c4, 0x00030d06);
    qtest_writel(qts, mmio + 0x16c8, 0x00cc0200);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x16c0) & 3, ==, 3);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x146c), ==, 0x52cc36df);
    qtest_writel(qts, mmio + 0x1434, 0);
    qtest_writel(qts, mmio + 0x1438, 0);
    qtest_writel(qts, mmio + 0x143c, (1 << 16) | 32);

    g_assert_cmphex(qtest_readl(qts, vram + 0x20000), ==, 0x01020300);
    g_assert_cmphex(qtest_readl(qts, vram + 0x2003c), ==, 0x0102030f);
    /* SC_BOTTOM_RIGHT is exclusive. */
    g_assert_cmphex(qtest_readl(qts, vram + 0x20040), ==, 0);
    qtest_quit(qts);
}

/* PAINT_MULTI with destination clipping and a non-square rectangle. */
static void test_cp_paint_multi(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint64_t vram = RV350_TEST_VRAM_BASE;
    const uint32_t ring[] = {
        0xc0069a00u, 0x52f036da, ((256 / 64) << 22) | ((vram + 0x20000) >> 10),
        0, 0x1fff1fff, 0x00abcdef, (1 << 16) | 2, (5 << 16) | 3,
    };

    rv350_memwrite(qts, vram + 0x1000, ring, sizeof(ring));
    qtest_writel(qts, mmio + 0x0700, vram + 0x1000);
    qtest_writel(qts, mmio + 0x0704, 0x08000000 | 8);
    qtest_writel(qts, mmio + 0x0714, ARRAY_SIZE(ring));

    g_assert_cmphex(qtest_readl(qts, vram + 0x20000 + 2 * 256 + 4), ==,
                    0x00abcdef);
    g_assert_cmphex(qtest_readl(qts, vram + 0x20000 + 4 * 256 + 5 * 4), ==,
                    0x00abcdef);
    g_assert_cmphex(qtest_readl(qts, vram + 0x20000 + 4 * 256 + 6 * 4), ==, 0);
    g_assert_cmphex(qtest_readl(qts, vram + 0x20000 + 5 * 256 + 4), ==, 0);
    qtest_quit(qts);
}

static void test_surface_macro_tile(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint64_t vram = RV350_TEST_VRAM_BASE;
    const uint32_t base = 0x100000, pitch = 2560;
    const uint32_t linear = base + 9 * pitch + 65 * 4;
    const uint32_t tiled = base + 8 * pitch + 2048 + 256 + 4;

    qtest_writel(qts, vram + linear, 0);
    qtest_writel(qts, mmio + 0x0b04, base);
    qtest_writel(qts, mmio + 0x0b08, base + pitch * 480 - 1);
    qtest_writel(qts, mmio + 0x0b0c, (1u << 16) | (pitch / 8));
    qtest_writel(qts, vram + linear, 0xa1b2c3d4);
    g_assert_cmphex(qtest_readl(qts, vram + linear), ==, 0xa1b2c3d4);
    g_assert_cmphex(qtest_readw(qts, vram + linear + 1), ==, 0xb2c3);

    /* Disabling translation exposes the physical layout. */
    qtest_writel(qts, mmio + 0x0b00, 1u << 8);
    g_assert_cmphex(qtest_readl(qts, vram + tiled), ==, 0xa1b2c3d4);
    g_assert_cmphex(qtest_readl(qts, vram + linear), ==, 0);
    qtest_quit(qts);
}

static void test_surface_micro_tile(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint64_t vram = RV350_TEST_VRAM_BASE;
    const uint32_t base = 0x100000, pitch = 512;
    const uint32_t linear = 35 * pitch + 138;
    /* Macro, micro-row, micro-column and byte within a 32-byte tile. */
    const uint32_t physical[] = {
        32 * pitch + 2048 + 128 * 2 + 16 + 10,
        32 * pitch + 2 * 2048 + 32 + 3 * 8 + 2,
    };

    qtest_writel(qts, mmio + 0x0b04, base);
    qtest_writel(qts, mmio + 0x0b08, base + pitch * 64 - 1);
    for (unsigned square = 0; square < 2; square++) {
        qtest_writel(qts, mmio + 0x0b00, 0);
        qtest_writel(qts, mmio + 0x0b0c,
                     ((square ? 7u : 3u) << 16) | pitch / 8);
        qtest_writel(qts, vram + base + linear, 0xa1b2c3d4);
        g_assert_cmphex(qtest_readl(qts, vram + base + linear), ==, 0xa1b2c3d4);
        qtest_writel(qts, mmio + 0x0b00, 1u << 8);
        g_assert_cmphex(qtest_readl(qts, vram + base + physical[square]),
                        ==, 0xa1b2c3d4);
    }
    qtest_quit(qts);
}

static void rv350_display_test_mode(uint32_t pix_width, const void *fb,
                                    size_t fb_size, const char *name,
                                    uint8_t r, uint8_t g, uint8_t b)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const int width = 640;
    const int height = 480;
    char *path = g_build_filename(g_get_tmp_dir(), name, NULL);

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);

    qtest_writel(qts, mmio + RV350_REG_CRTC_H_TOTAL,
                 ((640 / 8 - 1) << 16) | (800 / 8 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_V_TOTAL,
                 ((480 - 1) << 16) | (525 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_PITCH, 640 / 8);
    qtest_writel(qts, mmio + RV350_REG_CRTC_OFFSET, 0);
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN | pix_width);

    rv350_check_screendump(qts, path, width, height, r, g, b);

    g_free(path);
    qtest_quit(qts);
}

static void test_display_scanout_15bpp(void)
{
    const size_t fb_size = 640 * 480 * 2;
    uint16_t *fb = g_malloc(fb_size);
    size_t i;

    for (i = 0; i < fb_size / 2; i++) {
        fb[i] = 0x7c00;      /* RGB555 red */
    }
    rv350_display_test_mode(RV350_CRTC_PIX_WIDTH_15BPP, fb, fb_size,
                            "rv350-screendump15.ppm", 0xff, 0x00, 0x00);
    g_free(fb);
}

static void test_display_scanout_16bpp(void)
{
    const size_t fb_size = 640 * 480 * 2;
    uint16_t *fb = g_malloc(fb_size);
    size_t i;

    for (i = 0; i < fb_size / 2; i++) {
        fb[i] = 0x07e0;      /* RGB565 green */
    }
    rv350_display_test_mode(RV350_CRTC_PIX_WIDTH_16BPP, fb, fb_size,
                            "rv350-screendump16.ppm", 0x00, 0xff, 0x00);
    g_free(fb);
}

static void test_display_scanout_24bpp(void)
{
    const size_t fb_size = 640 * 480 * 3;
    uint8_t *fb = g_malloc(fb_size);
    size_t i;

    for (i = 0; i < 640 * 480; i++) {
        fb[i * 3 + 0] = 0x00; /* B */
        fb[i * 3 + 1] = 0x00; /* G */
        fb[i * 3 + 2] = 0xff; /* R */
    }
    rv350_display_test_mode(RV350_CRTC_PIX_WIDTH_24BPP, fb, fb_size,
                            "rv350-screendump24.ppm", 0xff, 0x00, 0x00);
    g_free(fb);
}

static void test_display_cursor(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint64_t cursor_offset = 0x200000;
    const size_t fb_size = 640 * 480 * 4;
    uint32_t *fb = g_malloc(fb_size);
    uint8_t cursor_data[64 * 8];
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump-cursor.ppm", NULL);
    size_t i;

    for (i = 0; i < fb_size / 4; i++) {
        fb[i] = 0x00ff0000;
    }
    memset(cursor_data, 0xaa, sizeof(cursor_data));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + cursor_offset,
                   cursor_data, sizeof(cursor_data));
    g_free(fb);

    qtest_writel(qts, mmio + RV350_REG_CRTC_H_TOTAL,
                 ((640 / 8 - 1) << 16) | (800 / 8 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_V_TOTAL,
                 ((480 - 1) << 16) | (525 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC_PITCH, 640 / 8);
    qtest_writel(qts, mmio + RV350_REG_CRTC_OFFSET, 0);
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN |
                 RV350_CRTC_PIX_WIDTH_32BPP);

    qtest_writel(qts, mmio + RV350_REG_CUR_OFFSET, cursor_offset);
    qtest_writel(qts, mmio + RV350_REG_CUR_POSN, (100 << 16) | 100);
    qtest_writel(qts, mmio + RV350_REG_CUR_OFF, 0);
    qtest_writel(qts, mmio + RV350_REG_CUR_CLR0, 0x000000ff);
    qtest_writel(qts, mmio + RV350_REG_CUR_CLR1, 0x00ff0000);
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN |
                 RV350_CRTC_CUR_EN | RV350_CRTC_PIX_WIDTH_32BPP);

    rv350_check_screendump(qts, path, 640, 480, 0xff, 0x00, 0x00);

    /* Disable the cursor again; this exercises the hide path too. */
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN |
                 RV350_CRTC_PIX_WIDTH_32BPP);

    g_free(path);
    qtest_quit(qts);
}

static void test_display_cursor_argb_position(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    uint32_t sprite[64 * 64] = { 0 };
    g_autofree char *path = g_build_filename(g_get_tmp_dir(),
                                            "rv350-cursor-argb.ppm", NULL);

    /* XP uses padding around the pointer and a zero cursor address. */
    sprite[12 * 64 + 36] = 0xffff0000;
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, sprite, sizeof(sprite));
    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, 0x100000, 640);
    qtest_writel(qts, mmio + RV350_REG_CUR_OFFSET, 0);
    qtest_writel(qts, mmio + RV350_REG_CUR_POSN, (100u << 16) | 100u);
    qtest_writel(qts, mmio + RV350_REG_CUR_OFF, (23u << 16) | 25u);
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN |
                 RV350_CRTC_CUR_EN | RV350_CRTC_PIX_WIDTH_32BPP |
                 (2u << 20));
    rv350_check_screendump_at(qts, path, 640, 480, 113, 112,
                              0x00, 0x00, 0x00);
    /* The native cursor must stay out of both scanout and guest VRAM. */
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_VRAM_BASE + 0x100000 +
                              (112 * 640 + 113) * 4), ==, 0);
    qtest_quit(qts);
}

static void test_display_cursor_bounds(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    /*
     * A mode switch can briefly leave CUR_OFFSET zero while the hotspot is
     * still 63.  The cursor code must reject the resulting underflow instead
     * of reading before VRAM.
     */
    qtest_writel(qts, mmio + RV350_REG_CUR_OFFSET, 0);
    qtest_writel(qts, mmio + RV350_REG_CUR_POSN, 0x80000000);
    qtest_writel(qts, mmio + RV350_REG_CUR_OFF, 0x003f003f);
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN |
                 RV350_CRTC_CUR_EN | RV350_CRTC_PIX_WIDTH_32BPP);

    qtest_quit(qts);
}

static void test_pll_registers(void)
{
    QTestState *qts = rv350_test_start();

    /* Non-atomic P1 PLL programming: 27 MHz / 1 * 1 / 1. */
    rv350_pll_write(qts, 0x02, 0);
    rv350_pll_write(qts, 0x03, 1u << 18);
    rv350_pll_write(qts, 0x07, 1);
    rv350_pll_write(qts, 0x08, 3);

    g_assert_cmphex(rv350_pll_read(qts, 0x03), ==, 1u << 18);
    g_assert_cmphex(rv350_pll_read(qts, 0x07), ==, 1);
    g_assert_cmphex(rv350_pll_read(qts, 0x08), ==, 3);

    /* A CLOCK_CNTL_DATA write without PLL_WR_EN must be ignored. */
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CLOCK_INDEX, 0x03);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CLOCK_DATA,
                 0xdeadbeef);
    g_assert_cmphex(rv350_pll_read(qts, 0x03), ==, 1u << 18);

    /* P2 PLL register storage. */
    rv350_pll_write(qts, 0x2a, 0);
    rv350_pll_write(qts, 0x2b, 1);
    rv350_pll_write(qts, 0x2c, 1);
    rv350_pll_write(qts, 0x2d, 3);
    g_assert_cmphex(rv350_pll_read(qts, 0x2b), ==, 1);
    g_assert_cmphex(rv350_pll_read(qts, 0x2c), ==, 1);
    g_assert_cmphex(rv350_pll_read(qts, 0x2d), ==, 3);

    /* Atomic update: bit 15 stays set until the staged write commits. */
    rv350_pll_write(qts, 0x02, 1u << 16);
    rv350_pll_write(qts, 0x03, 2u << 18);
    g_assert_cmphex(rv350_pll_read(qts, 0x03) & RV350_PLL_ATOMIC_W,
                    ==, RV350_PLL_ATOMIC_W);
    qtest_clock_step(qts, 2000000);
    g_assert_cmphex(rv350_pll_read(qts, 0x03) & RV350_PLL_ATOMIC_W, ==, 0);
    g_assert_cmphex(rv350_pll_read(qts, 0x03), ==, 2u << 18);

    qtest_quit(qts);
}

static void test_mc_indirect(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    qtest_writel(qts, mmio + RV350_REG_MC_IND_INDEX,
                 0x05 | RV350_MC_IND_WR_EN);
    qtest_writel(qts, mmio + RV350_REG_MC_IND_DATA, 0x12345678);
    qtest_writel(qts, mmio + RV350_REG_MC_IND_INDEX, 0x05);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_MC_IND_DATA), ==,
                    0x12345678);

    /* Data writes without WR_EN are rejected and must not alter storage. */
    qtest_writel(qts, mmio + RV350_REG_MC_IND_DATA, 0xdeadbeef);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_MC_IND_DATA), ==,
                    0x12345678);

    qtest_quit(qts);
}

static void test_mc_idle_masks(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    uint32_t status;

    status = qtest_readl(qts, mmio + RV350_REG_MC_STATUS);
    /*
     * Linux r300_mc_wait_for_idle() uses bit 4.  The analyzed ati2mtag
     * _vWaitMemoryIdle path polls bit 2 or bits 3:2.
     */
    g_assert_cmphex(status & (1u << 4), ==, 1u << 4);
    g_assert_cmphex(status & (1u << 2), ==, 1u << 2);
    g_assert_cmphex(status & (1u << 3), ==, 1u << 3);

    qtest_quit(qts);
}

static void test_mc_ready_sequence(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    /*
     * The RV350 VBIOS waits for MC_STATUS[1:0] == 3 after MEM_CNTL and
     * MEM_SDRAM_MODE_REG programming.  QEMU models the controller as ready
     * only after the SDRAM mode write.
     */
    g_assert_cmphex(qtest_readb(qts, mmio + RV350_REG_MC_STATUS) & 0x3, ==, 0);
    qtest_writel(qts, mmio + RV350_REG_MEM_CNTL, 0x00000061);
    g_assert_cmphex(qtest_readb(qts, mmio + RV350_REG_MC_STATUS) & 0x3, ==, 0);
    qtest_writel(qts, mmio + RV350_REG_MEM_SDRAM_MODE, 0x31320032);
    g_assert_cmphex(qtest_readb(qts, mmio + RV350_REG_MC_STATUS) & 0x3, ==,
                    RV350_MC_STATUS_READY);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_MC_STATUS) &
                    RV350_MC_STATUS_IDLE, ==, RV350_MC_STATUS_IDLE);

    /*
     * Once initialized, the emulated controller stays ready across later
     * MEM_CNTL programming (Catalyst rewrites it during mode changes).
     */
    qtest_writel(qts, mmio + RV350_REG_MEM_CNTL, 0x00000061);
    g_assert_cmphex(qtest_readb(qts, mmio + RV350_REG_MC_STATUS) & 0x3, ==,
                    RV350_MC_STATUS_READY);

    qtest_quit(qts);
}

static void test_display_scanout_8bpp(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const size_t fb_size = 640 * 480;
    uint8_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump8.ppm", NULL);

    memset(fb, 1, fb_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    qtest_writel(qts, mmio + RV350_REG_PALETTE_INDEX, 1);
    qtest_writel(qts, mmio + RV350_REG_PALETTE_DATA, 0x00ff0000);
    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_8BPP, 0, 640);

    rv350_check_screendump(qts, path, 640, 480, 0xff, 0x00, 0x00);

    g_free(path);
    qtest_quit(qts);
}

static void test_crtc_offset(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t offset = 0x100000;
    const size_t fb_size = 640 * 480 * 4;
    uint32_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump-offset.ppm", NULL);
    size_t i;

    for (i = 0; i < fb_size / 4; i++) {
        fb[i] = 0x00ff0000;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + offset, fb, fb_size);
    g_free(fb);

    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, offset, 640);
    rv350_check_screendump(qts, path, 640, 480, 0xff, 0x00, 0x00);

    g_free(path);
    qtest_quit(qts);
}

static void test_crtc_pitch(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t pitch_pixels = 800;
    const size_t fb_size = (size_t)pitch_pixels * 480 * 4;
    uint32_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump-pitch.ppm", NULL);
    uint32_t x;

    for (x = 0; x < pitch_pixels * 480; x++) {
        fb[x] = 0x000000ff;     /* blue */
    }
    for (x = 0; x < 640; x++) {
        fb[100 * pitch_pixels + x] = 0x00ff0000; /* red scanline */
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, 0, pitch_pixels);
    rv350_check_screendump_at(qts, path, 640, 480, 320, 100,
                              0xff, 0x00, 0x00);
    rv350_check_screendump_at(qts, path, 640, 480, 320, 240,
                              0x00, 0x00, 0xff);

    g_free(path);
    qtest_quit(qts);
}

static void rv350_fill_rect16(uint16_t *fb, int width, int x, int y,
                              int w, int h, uint16_t color)
{
    int py, px;

    for (py = y; py < y + h; py++) {
        for (px = x; px < x + w; px++) {
            fb[py * width + px] = color;
        }
    }
}

static void rv350_fill_rect24(uint8_t *fb, int width, int x, int y,
                              int w, int h, uint8_t b, uint8_t g, uint8_t r)
{
    int py, px;

    for (py = y; py < y + h; py++) {
        for (px = x; px < x + w; px++) {
            size_t off = ((size_t)py * width + px) * 3;
            fb[off + 0] = b;
            fb[off + 1] = g;
            fb[off + 2] = r;
        }
    }
}

static void rv350_fill_rect32(uint32_t *fb, int width, int x, int y,
                              int w, int h, uint32_t color)
{
    int py, px;

    for (py = y; py < y + h; py++) {
        for (px = x; px < x + w; px++) {
            fb[py * width + px] = color;
        }
    }
}

static void test_display_scanout_16bpp_rgb(void)
{
    QTestState *qts = rv350_test_start();
    const int width = 640;
    const int height = 480;
    const size_t fb_size = (size_t)width * height * 2;
    uint16_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump16-rgb.ppm", NULL);

    rv350_fill_rect16(fb, width, 0, 0, 320, 240, 0xf800);      /* red */
    rv350_fill_rect16(fb, width, 320, 0, 320, 240, 0x07e0);    /* green */
    rv350_fill_rect16(fb, width, 0, 240, 320, 240, 0x001f);    /* blue */
    rv350_fill_rect16(fb, width, 320, 240, 320, 240, 0xffff);  /* white */
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_16BPP, 0, width);
    rv350_check_screendump_at(qts, path, width, height, 160, 120,
                              0xff, 0x00, 0x00);
    rv350_check_screendump_at(qts, path, width, height, 480, 120,
                              0x00, 0xff, 0x00);
    rv350_check_screendump_at(qts, path, width, height, 160, 360,
                              0x00, 0x00, 0xff);
    rv350_check_screendump_at(qts, path, width, height, 480, 360,
                              0xff, 0xff, 0xff);

    g_free(path);
    qtest_quit(qts);
}

static void test_display_scanout_15bpp_rgb(void)
{
    QTestState *qts = rv350_test_start();
    const int width = 640;
    const int height = 480;
    const size_t fb_size = (size_t)width * height * 2;
    uint16_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump15-rgb.ppm", NULL);

    rv350_fill_rect16(fb, width, 0, 0, 320, 240, 0x7c00);      /* red */
    rv350_fill_rect16(fb, width, 320, 0, 320, 240, 0x03e0);    /* green */
    rv350_fill_rect16(fb, width, 0, 240, 320, 240, 0x001f);    /* blue */
    rv350_fill_rect16(fb, width, 320, 240, 320, 240, 0x7fff);  /* white */
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_15BPP, 0, width);
    rv350_check_screendump_at(qts, path, width, height, 160, 120,
                              0xff, 0x00, 0x00);
    rv350_check_screendump_at(qts, path, width, height, 480, 120,
                              0x00, 0xff, 0x00);
    rv350_check_screendump_at(qts, path, width, height, 160, 360,
                              0x00, 0x00, 0xff);
    rv350_check_screendump_at(qts, path, width, height, 480, 360,
                              0xff, 0xff, 0xff);

    g_free(path);
    qtest_quit(qts);
}

static void test_display_scanout_24bpp_bgr(void)
{
    QTestState *qts = rv350_test_start();
    const int width = 640;
    const int height = 480;
    const size_t fb_size = (size_t)width * height * 3;
    uint8_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump24-bgr.ppm", NULL);

    rv350_fill_rect24(fb, width, 0, 0, 320, 240, 0x00, 0x00, 0xff);
    rv350_fill_rect24(fb, width, 320, 0, 320, 240, 0x00, 0xff, 0x00);
    rv350_fill_rect24(fb, width, 0, 240, 320, 240, 0xff, 0x00, 0x00);
    rv350_fill_rect24(fb, width, 320, 240, 320, 240, 0xff, 0xff, 0xff);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_24BPP, 0, width);
    rv350_check_screendump_at(qts, path, width, height, 160, 120,
                              0xff, 0x00, 0x00);
    rv350_check_screendump_at(qts, path, width, height, 480, 120,
                              0x00, 0xff, 0x00);
    rv350_check_screendump_at(qts, path, width, height, 160, 360,
                              0x00, 0x00, 0xff);
    rv350_check_screendump_at(qts, path, width, height, 480, 360,
                              0xff, 0xff, 0xff);

    g_free(path);
    qtest_quit(qts);
}

static void test_display_scanout_32bpp_xbits(void)
{
    QTestState *qts = rv350_test_start();
    const int width = 640;
    const int height = 480;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump32-xbits.ppm", NULL);

    /* The X byte must not affect the decoded color. */
    rv350_fill_rect32(fb, width, 0, 0, 320, 240, 0x00ff0000);
    rv350_fill_rect32(fb, width, 320, 0, 320, 240, 0xffff0000);
    rv350_fill_rect32(fb, width, 0, 240, 320, 240, 0x000000ff);
    rv350_fill_rect32(fb, width, 320, 240, 320, 240, 0xaa0000ff);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, 0, width);
    rv350_check_screendump_at(qts, path, width, height, 160, 120,
                              0xff, 0x00, 0x00);
    rv350_check_screendump_at(qts, path, width, height, 480, 120,
                              0xff, 0x00, 0x00);
    rv350_check_screendump_at(qts, path, width, height, 160, 360,
                              0x00, 0x00, 0xff);
    rv350_check_screendump_at(qts, path, width, height, 480, 360,
                              0x00, 0x00, 0xff);

    g_free(path);
    qtest_quit(qts);
}

static void test_display_scanout_8bpp_palette_max(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const int width = 640;
    const int height = 480;
    const size_t fb_size = (size_t)width * height;
    uint8_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump8-max.ppm", NULL);

    memset(fb, 0xff, fb_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    qtest_writel(qts, mmio + RV350_REG_PALETTE_INDEX, 255);
    qtest_writel(qts, mmio + RV350_REG_PALETTE_DATA, 0x0000ff00);
    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_8BPP, 0, width);
    rv350_check_screendump(qts, path, width, height, 0x00, 0xff, 0x00);

    g_free(path);
    qtest_quit(qts);
}

static void rv350_config_crtc2(QTestState *qts, uint32_t pix_width,
                               uint32_t offset, uint32_t pitch_pixels)
{
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    qtest_writel(qts, mmio + RV350_REG_CRTC2_H_TOTAL,
                 ((640 / 8 - 1) << 16) | (800 / 8 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC2_V_TOTAL,
                 ((480 - 1) << 16) | (525 - 1));
    qtest_writel(qts, mmio + RV350_REG_CRTC2_PITCH, pitch_pixels / 8);
    qtest_writel(qts, mmio + RV350_REG_CRTC2_OFFSET, offset);
    qtest_writel(qts, mmio + RV350_REG_CRTC2_GEN_CNTL,
                 RV350_CRTC_EXT_DISP_EN | RV350_CRTC_EN | pix_width);
}

static void test_display_scanout_crtc2(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t offset = 0x200000;
    const int width = 640;
    const int height = 480;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump-crtc2.ppm", NULL);
    size_t i;

    for (i = 0; i < fb_size / 4; i++) {
        fb[i] = 0x0000ff00;    /* green */
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + offset, fb, fb_size);
    g_free(fb);

    rv350_config_crtc2(qts, RV350_CRTC_PIX_WIDTH_32BPP, offset, width);
    rv350_check_screendump(qts, path, width, height, 0x00, 0xff, 0x00);

    g_free(path);
    qtest_quit(qts);
}

static void test_display_offset_pitch(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t offset = 0x100000;
    const uint32_t pitch_pixels = 800;
    const size_t fb_size = (size_t)pitch_pixels * 480 * 4;
    uint32_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-screendump-offset-pitch.ppm", NULL);
    uint32_t x;

    for (x = 0; x < pitch_pixels * 480; x++) {
        fb[x] = 0x000000ff;     /* blue */
    }
    for (x = 0; x < 640; x++) {
        fb[100 * pitch_pixels + x] = 0x00ff0000;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + offset, fb, fb_size);
    g_free(fb);

    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, offset, pitch_pixels);
    rv350_check_screendump_at(qts, path, 640, 480, 320, 100,
                              0xff, 0x00, 0x00);
    rv350_check_screendump_at(qts, path, 640, 480, 320, 240,
                              0x00, 0x00, 0xff);

    g_free(path);
    qtest_quit(qts);
}

static void test_vblank_dynamic(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint64_t frame_ns =
        (uint64_t)NANOSECONDS_PER_SECOND * 800 * 525 / 27000000;
    const uint64_t blank_ns = DIV_ROUND_UP(frame_ns * 480, 525);

    rv350_pll_write(qts, 0x02, 0);
    rv350_pll_write(qts, 0x03, 1u << 18);
    rv350_pll_write(qts, 0x07, 1);
    rv350_pll_write(qts, 0x08, 3);
    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, 0, 640);

    qtest_writel(qts, mmio + RV350_REG_GEN_INT_STAT, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x0210), ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x0310), ==, 0);
    qtest_clock_step(qts, blank_ns + 1000);
    g_assert_cmpuint(qtest_readl(qts, mmio + 0x0210) >> 16, ==, 480);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_GEN_INT_STAT) &
                    RV350_GEN_VBLANK_STAT, ==, RV350_GEN_VBLANK_STAT);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_CRTC_STATUS) &
                    RV350_CRTC_VBLANK_CUR, ==, RV350_CRTC_VBLANK_CUR);

    /* W1C byte writes must not clear bits in untouched bytes. */
    qtest_writeb(qts, mmio + RV350_REG_GEN_INT_STAT + 3, 0xff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_GEN_INT_STAT) &
                    RV350_GEN_VBLANK_STAT, ==, RV350_GEN_VBLANK_STAT);
    qtest_writeb(qts, mmio + RV350_REG_GEN_INT_STAT, 0x01);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_GEN_INT_STAT) &
                    RV350_GEN_VBLANK_STAT, ==, 0);

    qtest_writel(qts, mmio + RV350_REG_GEN_INT_STAT, RV350_GEN_VBLANK_STAT);
    qtest_clock_step(qts, frame_ns - blank_ns);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_CRTC_STATUS) &
                    RV350_CRTC_VBLANK_CUR, ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x0210), ==, 0);
    g_assert_cmpuint(qtest_readl(qts, mmio + 0x0214), ==, 1);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_GEN_INT_STAT) &
                    RV350_GEN_VBLANK_STAT, ==, 0);
    qtest_clock_step(qts, blank_ns);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_GEN_INT_STAT) &
                    RV350_GEN_VBLANK_STAT, ==, RV350_GEN_VBLANK_STAT);

    qtest_quit(qts);
}

static void test_reset_lifecycle(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const size_t fb8_size = 640 * 480;
    const size_t fb32_size = 640 * 480 * 4;
    uint8_t *fb8 = g_malloc(fb8_size);
    uint32_t *fb32 = g_malloc(fb32_size);
    QDict *resp;
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-lifecycle.ppm", NULL);
    size_t i;

    memset(fb8, 2, fb8_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb8, fb8_size);
    qtest_writel(qts, mmio + RV350_REG_PALETTE_INDEX, 2);
    qtest_writel(qts, mmio + RV350_REG_PALETTE_DATA, 0x0000ff00);
    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_8BPP, 0, 640);
    rv350_check_screendump(qts, path, 640, 480, 0x00, 0xff, 0x00);

    resp = qtest_qmp(qts, "{'execute': 'system_reset'}");
    qobject_unref(resp);
    qtest_qmp_eventwait(qts, "RESET");
    rv350_map_bars(qts);

    for (i = 0; i < fb32_size / 4; i++) {
        fb32[i] = 0x00ff0000;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb32, fb32_size);
    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, 0, 640);
    rv350_check_screendump(qts, path, 640, 480, 0xff, 0x00, 0x00);

    g_free(fb8);
    g_free(fb32);
    g_free(path);
    qtest_quit(qts);
}

static void test_mmio_indirect(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint64_t fb = RV350_TEST_VRAM_BASE;

    /* MM_INDEX bit 31 selects the linear framebuffer aperture. */
    qtest_writel(qts, mmio + RV350_REG_MM_INDEX, 0x80000100);
    qtest_writel(qts, mmio + RV350_REG_MM_DATA, 0x11223344);
    g_assert_cmphex(qtest_readl(qts, fb + 0x100), ==, 0x11223344);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_MM_DATA), ==,
                    0x11223344);

    qtest_writeb(qts, mmio + RV350_REG_MM_DATA + 1, 0xaa);
    g_assert_cmphex(qtest_readb(qts, fb + 0x101), ==, 0xaa);
    g_assert_cmphex(qtest_readb(qts, mmio + RV350_REG_MM_DATA + 1), ==, 0xaa);

    /* Register path: MM_DATA can reach a normal MMIO register. */
    qtest_writel(qts, mmio + RV350_REG_MM_INDEX, RV350_REG_BIOS_0);
    qtest_writel(qts, mmio + RV350_REG_MM_DATA, 0x55667788);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_BIOS_0), ==,
                    0x55667788);

    /* MM_INDEX must not alias MM_INDEX/MM_DATA and recurse forever. */
    qtest_writel(qts, mmio + RV350_REG_MM_INDEX, RV350_REG_MM_DATA);
    qtest_writel(qts, mmio + RV350_REG_MM_DATA, 0xffffffff);

    qtest_quit(qts);
}

static void test_pci_gart_registers(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    qtest_writel(qts, mmio + RV350_REG_AIC_PT_BASE, 0x12345000);
    qtest_writel(qts, mmio + RV350_REG_AIC_LO_ADDR, 0xe0000000);
    qtest_writel(qts, mmio + RV350_REG_AIC_HI_ADDR, 0xe1ffffff);
    qtest_writel(qts, mmio + RV350_REG_AIC_CNTL, 1);

    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_AIC_CNTL), ==, 1);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_AIC_PT_BASE), ==,
                    0x12345000);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_AIC_LO_ADDR), ==,
                    0xe0000000);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_AIC_HI_ADDR), ==,
                    0xe1ffffff);

    qtest_writel(qts, mmio + RV350_REG_AIC_CNTL, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_AIC_CNTL), ==, 0);

    qtest_quit(qts);
}

static uint32_t rv350_2d_gui(uint32_t datatype, uint8_t rop,
                             uint32_t brush_type)
{
    return RV350_GMC_DST_PITCH_OFFSET_CNTL |
           (brush_type & RV350_GMC_BRUSH_MASK) |
           ((datatype & 0xf) << 8) |
           ((uint32_t)rop << 16);
}

static void rv350_2d_setup_common(QTestState *qts, uint32_t gui,
                                  uint32_t brush, uint32_t write_mask)
{
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    qtest_writel(qts, mmio + RV350_REG_DP_GUI_MASTER_CNTL, gui);
    qtest_writel(qts, mmio + RV350_REG_DP_BRUSH_FRGD_CLR, brush);
    qtest_writel(qts, mmio + RV350_REG_DP_WRITE_MASK, write_mask);
    qtest_writel(qts, mmio + RV350_REG_DP_CNTL,
                 RV350_DP_X_LEFT_TO_RIGHT | RV350_DP_Y_TOP_TO_BOTTOM);
    qtest_writel(qts, mmio + RV350_REG_SC_LEFT, 0);
    qtest_writel(qts, mmio + RV350_REG_SC_TOP, 0);
    qtest_writel(qts, mmio + RV350_REG_SC_RIGHT, 0x3fff);
    qtest_writel(qts, mmio + RV350_REG_SC_BOTTOM, 0x3fff);
}

static void rv350_2d_setup_combined(QTestState *qts, uint32_t datatype,
                                    uint8_t rop, uint32_t brush_type,
                                    uint32_t brush, uint32_t base,
                                    uint32_t pitch, uint32_t extra)
{
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    rv350_2d_setup_common(qts, rv350_2d_gui(datatype, rop, brush_type),
                          brush, 0xffffffff);
    qtest_writel(qts, mmio + RV350_REG_DST_PITCH_OFFSET,
                 ((pitch / 64) << 22) | (base >> 10) | extra);
}

static void rv350_2d_setup_separate(QTestState *qts, uint32_t datatype,
                                    uint8_t rop, uint32_t brush_type,
                                    uint32_t brush, uint32_t offset,
                                    uint32_t pitch)
{
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    uint32_t gui = rv350_2d_gui(datatype, rop, brush_type) &
                   ~RV350_GMC_DST_PITCH_OFFSET_CNTL;

    rv350_2d_setup_common(qts, gui, brush, 0xffffffff);
    qtest_writel(qts, mmio + RV350_REG_DST_OFFSET, offset);
    qtest_writel(qts, mmio + RV350_REG_DST_PITCH, pitch);
}

static void rv350_2d_setup_default(QTestState *qts, uint32_t datatype,
                                   uint8_t rop, uint32_t brush_type,
                                   uint32_t brush, uint32_t offset,
                                   uint32_t pitch)
{
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    uint32_t gui = rv350_2d_gui(datatype, rop, brush_type) &
                   ~RV350_GMC_DST_PITCH_OFFSET_CNTL;

    rv350_2d_setup_common(qts, gui, brush, 0xffffffff);
    qtest_writel(qts, mmio + RV350_REG_DEFAULT_OFFSET, offset);
    qtest_writel(qts, mmio + RV350_REG_DEFAULT_PITCH, pitch);
}

static void rv350_2d_trigger(QTestState *qts, int x, int y, int w, int h)
{
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    qtest_writel(qts, mmio + RV350_REG_DST_X, x);
    qtest_writel(qts, mmio + RV350_REG_DST_Y, y);
    qtest_writel(qts, mmio + RV350_REG_DST_HEIGHT_WIDTH,
                 ((uint32_t)h << 16) | (uint32_t)w);
}

static void rv350_2d_setup_blit(QTestState *qts, uint32_t datatype,
                                uint8_t rop, uint32_t src_base,
                                uint32_t src_pitch, uint32_t dst_base,
                                uint32_t dst_pitch, uint32_t brush)
{
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    uint32_t gui = RV350_GMC_SRC_PITCH_OFFSET_CNTL |
                   RV350_GMC_DST_PITCH_OFFSET_CNTL |
                   RV350_GMC_BRUSH_SOLID_COLOR |
                   ((datatype & 0xfu) << 8) |
                   RV350_GMC_SRC_DATATYPE_COLOR |
                   RV350_GMC_SRC_SOURCE_MEMORY |
                   ((uint32_t)rop << 16);

    qtest_writel(qts, mmio + RV350_REG_DP_GUI_MASTER_CNTL, gui);
    qtest_writel(qts, mmio + RV350_REG_SRC_PITCH_OFFSET,
                 ((src_pitch / 64) << 22) | (src_base >> 10));
    qtest_writel(qts, mmio + RV350_REG_DST_PITCH_OFFSET,
                 ((dst_pitch / 64) << 22) | (dst_base >> 10));
    qtest_writel(qts, mmio + RV350_REG_DP_BRUSH_FRGD_CLR, brush);
    qtest_writel(qts, mmio + RV350_REG_DP_WRITE_MASK, 0xffffffff);
    qtest_writel(qts, mmio + RV350_REG_DP_CNTL,
                 RV350_DP_X_LEFT_TO_RIGHT | RV350_DP_Y_TOP_TO_BOTTOM);
    qtest_writel(qts, mmio + RV350_REG_SC_LEFT, 0);
    qtest_writel(qts, mmio + RV350_REG_SC_TOP, 0);
    qtest_writel(qts, mmio + RV350_REG_SC_RIGHT, 0x3fff);
    qtest_writel(qts, mmio + RV350_REG_SC_BOTTOM, 0x3fff);
}

static void test_2d_fill_32bpp(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x10000;
    const int width = 64;
    const int height = 64;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t *fb = g_malloc(fb_size);
    uint32_t *out = g_malloc(fb_size);
    int x, y;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x11223344,
                            0xe0000000u + vram_offset, 256, 0);
    rv350_2d_trigger(qts, 8, 8, 16, 16);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            bool inside = x >= 8 && x < 24 && y >= 8 && y < 24;
            g_assert_cmphex(out[y * width + x], ==,
                            inside ? 0x11223344 : 0xdeadbeef);
        }
    }

    g_free(fb);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_fill_16bpp(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x20000;
    const int width = 64;
    const int height = 64;
    const size_t fb_size = (size_t)width * height * 2;
    uint16_t *fb = g_malloc(fb_size);
    uint16_t *out = g_malloc(fb_size);
    int x, y;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0x1234;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 4, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0xabcd,
                            0xe0000000u + vram_offset, 128, 0);
    rv350_2d_trigger(qts, 8, 8, 16, 16);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            bool inside = x >= 8 && x < 24 && y >= 8 && y < 24;
            g_assert_cmphex(out[y * width + x], ==,
                            inside ? 0xabcd : 0x1234);
        }
    }

    g_free(fb);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_fill_15bpp(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x30000;
    const int width = 64;
    const int height = 64;
    const size_t fb_size = (size_t)width * height * 2;
    uint16_t *fb = g_malloc(fb_size);
    uint16_t *out = g_malloc(fb_size);
    int x, y;

    memset(fb, 0, fb_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 3, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x7e1f,
                            0xe0000000u + vram_offset, 128, 0);
    rv350_2d_trigger(qts, 8, 8, 16, 16);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            bool inside = x >= 8 && x < 24 && y >= 8 && y < 24;
            g_assert_cmphex(out[y * width + x], ==, inside ? 0x7e1f : 0);
        }
    }

    g_free(fb);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_fill_8bpp(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x40000;
    const int width = 64;
    const int height = 64;
    const size_t fb_size = (size_t)width * height;
    uint8_t *fb = g_malloc(fb_size);
    uint8_t *out = g_malloc(fb_size);
    int x, y;

    memset(fb, 0xa5, fb_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 2, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x5a,
                            0xe0000000u + vram_offset, 64, 0);
    rv350_2d_trigger(qts, 8, 8, 16, 16);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            bool inside = x >= 8 && x < 24 && y >= 8 && y < 24;
            g_assert_cmphex(out[y * width + x], ==, inside ? 0x5a : 0xa5);
        }
    }

    g_free(fb);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_fill_24bpp(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x50000;
    const int width = 64;
    const int height = 64;
    const size_t fb_size = (size_t)width * height * 3;
    uint8_t *fb = g_malloc(fb_size);
    uint8_t *out = g_malloc(fb_size);
    int x, y;

    memset(fb, 0, fb_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 5, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x123456,
                            0xe0000000u + vram_offset, 192, 0);
    rv350_2d_trigger(qts, 8, 8, 16, 16);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            size_t off = ((size_t)y * width + x) * 3;
            bool inside = x >= 8 && x < 24 && y >= 8 && y < 24;

            g_assert_cmphex(out[off + 0], ==, inside ? 0x56 : 0);
            g_assert_cmphex(out[off + 1], ==, inside ? 0x34 : 0);
            g_assert_cmphex(out[off + 2], ==, inside ? 0x12 : 0);
        }
    }

    g_free(fb);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_fill_blackness_whiteness(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x60000;
    const int width = 32;
    const int height = 32;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t *fb = g_malloc(fb_size);
    uint32_t *out = g_malloc(fb_size);
    int x, y;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0xffffffff;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_BLACKNESS,
                            RV350_GMC_BRUSH_NONE, 0xffffffff,
                            0xe0000000u + vram_offset, 128, 0);
    rv350_2d_trigger(qts, 0, 0, 16, 16);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            bool inside = x < 16 && y < 16;
            g_assert_cmphex(out[y * width + x], ==, inside ? 0 : 0xffffffff);
        }
    }

    for (x = 0; x < width * height; x++) {
        fb[x] = 0;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_WHITENESS,
                            RV350_GMC_BRUSH_NONE, 0,
                            0xe0000000u + vram_offset, 128, 0);
    rv350_2d_trigger(qts, 0, 0, 16, 16);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            bool inside = x < 16 && y < 16;
            g_assert_cmphex(out[y * width + x], ==,
                            inside ? 0xffffffff : 0);
        }
    }

    g_free(fb);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_write_mask(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x70000;
    const int width = 16;
    const int height = 16;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t *fb = g_malloc(fb_size);
    uint32_t *out = g_malloc(fb_size);
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    int x;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0x11223344;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0xffffffff,
                            0xe0000000u + vram_offset, 64, 0);
    qtest_writel(qts, mmio + RV350_REG_DP_WRITE_MASK, 0x00ff00ff);
    rv350_2d_trigger(qts, 4, 4, 1, 1);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[4 * width + 4], ==, 0x11ff33ff);
    g_assert_cmphex(out[0], ==, 0x11223344);

    g_free(fb);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_scissor(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x80000;
    const int width = 64;
    const int height = 64;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t *fb = g_malloc(fb_size);
    uint32_t *out = g_malloc(fb_size);
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    int x, y;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x55667788,
                            0xe0000000u + vram_offset, 256, 0);
    qtest_writel(qts, mmio + RV350_REG_SC_LEFT, 16);
    qtest_writel(qts, mmio + RV350_REG_SC_TOP, 16);
    qtest_writel(qts, mmio + RV350_REG_SC_RIGHT, 31);
    qtest_writel(qts, mmio + RV350_REG_SC_BOTTOM, 31);
    rv350_2d_trigger(qts, 0, 0, 64, 64);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            bool inside = x >= 16 && x < 32 && y >= 16 && y < 32;
            g_assert_cmphex(out[y * width + x], ==,
                            inside ? 0x55667788 : 0xdeadbeef);
        }
    }

    g_free(fb);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_vram_start(void)
{
    QTestState *qts = rv350_test_start();
    const int width = 16;
    const int height = 16;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t *fb = g_malloc(fb_size);
    uint32_t *out = g_malloc(fb_size);
    int x;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x00aa55aa,
                            0xe0000000u, 64, 0);
    rv350_2d_trigger(qts, 0, 0, 8, 8);

    qtest_memread(qts, RV350_TEST_VRAM_BASE, out, fb_size);
    g_assert_cmphex(out[0], ==, 0x00aa55aa);
    g_assert_cmphex(out[7 * width + 7], ==, 0x00aa55aa);
    g_assert_cmphex(out[8 * width + 8], ==, 0xdeadbeef);

    g_free(fb);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_vram_end(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x7ffff00;
    const uint64_t addr = RV350_TEST_VRAM_BASE + vram_offset;
    uint32_t sentinel[2] = { 0x12345678, 0x12345678 };
    uint32_t first, last;

    rv350_memwrite(qts, addr, sentinel, sizeof(sentinel));

    /* 65 pixels at the end cross the last VRAM byte: reject as a whole. */
    rv350_2d_setup_separate(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0xaabbccdd,
                            0xe7ffff00u, 64);
    rv350_2d_trigger(qts, 0, 0, 65, 1);
    qtest_memread(qts, addr, sentinel, sizeof(sentinel));
    g_assert_cmphex(sentinel[0], ==, 0x12345678);
    g_assert_cmphex(sentinel[1], ==, 0x12345678);

    /* 64 pixels end exactly at the last VRAM byte: this is valid. */
    rv350_2d_trigger(qts, 0, 0, 64, 1);
    qtest_memread(qts, addr, &first, sizeof(first));
    qtest_memread(qts, addr + 252, &last, sizeof(last));
    g_assert_cmphex(first, ==, 0xaabbccdd);
    g_assert_cmphex(last, ==, 0xaabbccdd);

    qtest_quit(qts);
}

static void test_2d_invalid_datatype(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x90000;
    const size_t fb_size = 16 * 16 * 4;
    uint32_t fb[16 * 16];
    uint32_t out[16 * 16];
    int x;

    for (x = 0; x < 16 * 16; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 1, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x11223344,
                            0xe0000000u + vram_offset, 64, 0);
    rv350_2d_trigger(qts, 0, 0, 8, 8);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (x = 0; x < 16 * 16; x++) {
        g_assert_cmphex(out[x], ==, 0xdeadbeef);
    }

    qtest_quit(qts);
}

static void test_2d_tiling(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0xa0000;
    const size_t fb_size = 16 * 16 * 4;
    uint32_t fb[16 * 16];
    uint32_t out[16 * 16];
    int x;

    for (x = 0; x < 16 * 16; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x11223344,
                            0xe0000000u + vram_offset, 64,
                            0x40000000u);
    rv350_2d_trigger(qts, 0, 0, 8, 8);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0x11223344);
    g_assert_cmphex(out[7], ==, 0x11223344);
    g_assert_cmphex(out[8], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_2d_reset(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0xb0000;
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    QDict *resp;

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x11223344,
                            0xe0000000u + vram_offset, 64, 0);
    rv350_2d_trigger(qts, 0, 0, 8, 8);

    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DP_GUI_MASTER_CNTL),
                    ==, rv350_2d_gui(6, RV350_2D_ROP_PATCOPY,
                                     RV350_GMC_BRUSH_SOLID_COLOR));
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_SC_RIGHT), ==, 0x3fff);

    resp = qtest_qmp(qts, "{'execute': 'system_reset'}");
    qobject_unref(resp);
    qtest_qmp_eventwait(qts, "RESET");
    rv350_map_bars(qts);

    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_OFFSET), ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_PITCH), ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_PITCH_OFFSET),
                    ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DP_GUI_MASTER_CNTL),
                    ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DP_WRITE_MASK), ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_SC_LEFT), ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_SC_RIGHT), ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_RBBM_STATUS) &
                    RV350_RBBM_FIFOCNT_MASK, ==, RV350_RBBM_IDLE_FIFO);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_RBBM_STATUS) &
                    (1u << 31), ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x0790) & 0x1f, ==, 2);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x07b0) & 0x1f, ==, 8);

    qtest_quit(qts);
}

static void test_2d_mmio_indirect(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0xc0000;
    const int width = 16;
    const int height = 16;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t fb[16 * 16];
    uint32_t out[16 * 16];
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    int x;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x00cc33cc,
                            0xe0000000u + vram_offset, 64, 0);

    qtest_writel(qts, mmio + RV350_REG_MM_INDEX, RV350_REG_DST_X);
    qtest_writel(qts, mmio + RV350_REG_MM_DATA, 4);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_X), ==, 4);

    qtest_writel(qts, mmio + RV350_REG_MM_INDEX, RV350_REG_DST_Y);
    qtest_writel(qts, mmio + RV350_REG_MM_DATA, 5);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_Y), ==, 5);

    qtest_writel(qts, mmio + RV350_REG_MM_INDEX, RV350_REG_DST_HEIGHT_WIDTH);
    qtest_writel(qts, mmio + RV350_REG_MM_DATA, (2u << 16) | 3u);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[5 * width + 4], ==, 0x00cc33cc);
    g_assert_cmphex(out[6 * width + 6], ==, 0x00cc33cc);
    g_assert_cmphex(out[5 * width + 7], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_2d_display_integration(void)
{
    QTestState *qts = rv350_test_start();
    const int width = 640;
    const int height = 480;
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-2d-display.ppm", NULL);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x0000ff00,
                            0xe0000000u, 2560, 0);
    rv350_2d_trigger(qts, 0, 0, width, height);
    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, 0, width);
    rv350_check_screendump(qts, path, width, height, 0x00, 0xff, 0x00);

    g_free(path);
    qtest_quit(qts);
}

static void test_2d_rop3_pattern(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0xe0000;
    const int width = 16;
    const int height = 16;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t fb[16 * 16];
    uint32_t out[16 * 16];
    int x;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0x5a5a5a5a;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0xa5a5a5a5,
                            0xe0000000u + vram_offset, 64, 0);
    rv350_2d_trigger(qts, 0, 0, 4, 4);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0xa5a5a5a5);
    g_assert_cmphex(out[5 * width + 5], ==, 0x5a5a5a5a);

    for (x = 0; x < width * height; x++) {
        fb[x] = 0xffffffff;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);
    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0,
                            0xe0000000u + vram_offset, 64, 0);
    rv350_2d_trigger(qts, 0, 0, 4, 4);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0);
    g_assert_cmphex(out[5 * width + 5], ==, 0xffffffff);

    qtest_quit(qts);
}

static void test_2d_unsupported_rop(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0xf0000;
    const size_t fb_size = 16 * 16 * 4;
    uint32_t fb[16 * 16];
    uint32_t out[16 * 16];
    int x;

    for (x = 0; x < 16 * 16; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, 0xcc, RV350_GMC_BRUSH_SOLID_COLOR,
                            0x11223344, 0xe0000000u + vram_offset, 64, 0);
    rv350_2d_trigger(qts, 0, 0, 8, 8);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (x = 0; x < 16 * 16; x++) {
        g_assert_cmphex(out[x], ==, 0xdeadbeef);
    }

    qtest_quit(qts);
}

static void test_2d_15bpp_bit15(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x100000;
    const int width = 16;
    const int height = 16;
    const size_t fb_size = (size_t)width * height * 2;
    uint16_t fb[16 * 16];
    uint16_t out[16 * 16];

    memset(fb, 0, fb_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);
    rv350_2d_setup_combined(qts, 3, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0xffff,
                            0xe0000000u + vram_offset, 128, 0);
    rv350_2d_trigger(qts, 0, 0, 1, 1);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0xffff);

    memset(fb, 0, fb_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);
    rv350_2d_setup_combined(qts, 3, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x7fff,
                            0xe0000000u + vram_offset, 128, 0);
    rv350_2d_trigger(qts, 0, 0, 1, 1);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0x7fff);

    qtest_quit(qts);
}

static void test_2d_24bpp_pitch(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x110000;
    const uint32_t pitch = 193;
    const size_t fb_size = 2 * pitch + 12;
    uint8_t fb[2 * 193 + 12];
    uint8_t *out;
    int x;

    memset(fb, 0xaa, fb_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_separate(qts, 5, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x123456,
                            0xe0000000u + vram_offset, pitch);
    rv350_2d_trigger(qts, 0, 0, 4, 2);

    out = g_malloc(fb_size);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0x56);
    g_assert_cmphex(out[1], ==, 0x34);
    g_assert_cmphex(out[2], ==, 0x12);
    g_assert_cmphex(out[9], ==, 0x56);
    g_assert_cmphex(out[10], ==, 0x34);
    g_assert_cmphex(out[11], ==, 0x12);
    g_assert_cmphex(out[12], ==, 0xaa);
    g_assert_cmphex(out[192], ==, 0xaa);
    g_assert_cmphex(out[193], ==, 0x56);
    g_assert_cmphex(out[202], ==, 0x56);
    g_assert_cmphex(out[205], ==, 0xaa);
    for (x = 0; x < 12; x++) {
        g_assert_cmphex(out[193 + x], ==, (x % 3 == 0) ? 0x56 :
                        (x % 3 == 1) ? 0x34 : 0x12);
    }

    g_free(out);
    qtest_quit(qts);
}

static void test_2d_32bpp_xbyte(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x120000;
    const size_t fb_size = 16 * 16 * 4;
    uint32_t fb[16 * 16];
    uint32_t out[16 * 16];
    int x;

    memset(fb, 0, fb_size);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0xaabbccdd,
                            0xe0000000u + vram_offset, 64, 0);
    rv350_2d_trigger(qts, 0, 0, 1, 1);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0xaabbccdd);

    for (x = 1; x < 16 * 16; x++) {
        g_assert_cmphex(out[x], ==, 0);
    }

    qtest_quit(qts);
}

static void test_2d_scissor_edge(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x130000;
    const int width = 16;
    const int height = 16;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t fb[16 * 16];
    uint32_t out[16 * 16];
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    int x;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x55667788,
                            0xe0000000u + vram_offset, 64, 0);
    qtest_writel(qts, mmio + RV350_REG_SC_RIGHT, 0);
    qtest_writel(qts, mmio + RV350_REG_SC_BOTTOM, 0);
    rv350_2d_trigger(qts, 0, 0, 2, 2);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0x55667788);
    g_assert_cmphex(out[1], ==, 0xdeadbeef);
    g_assert_cmphex(out[width], ==, 0xdeadbeef);
    g_assert_cmphex(out[width + 1], ==, 0xdeadbeef);

    qtest_writel(qts, mmio + RV350_REG_SC_LEFT, 1);
    qtest_writel(qts, mmio + RV350_REG_SC_RIGHT, 0);
    rv350_2d_trigger(qts, 0, 0, 16, 16);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0x55667788);
    g_assert_cmphex(out[1], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_2d_coord_overflow(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x140000;
    const size_t fb_size = 0x10000;
    uint32_t fb[0x4000];
    uint32_t value;
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    int x;

    for (x = 0; x < 0x4000; x++) {
        fb[x] = 0x5a5a5a5a;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_separate(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x11223344,
                            0xe0000000u + vram_offset, 0x3fff);
    qtest_writel(qts, mmio + RV350_REG_DP_CNTL, RV350_DP_Y_TOP_TO_BOTTOM);
    rv350_2d_trigger(qts, 0x3fff, 0, 0x3fff, 1);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, &value,
                  sizeof(value));
    g_assert_cmphex(value, ==, 0x5a5a5a5a);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset + 4,
                  &value, sizeof(value));
    g_assert_cmphex(value, ==, 0x11223344);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset + 0xfffc,
                  &value, sizeof(value));
    g_assert_cmphex(value, ==, 0x11223344);

    /* A right-to-left fill from x=0 clips the negative start to column 0. */
    for (x = 0; x < 0x4000; x++) {
        fb[x] = 0x5a5a5a5a;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);
    rv350_2d_trigger(qts, 0, 0, 0x3fff, 1);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, &value,
                  sizeof(value));
    g_assert_cmphex(value, ==, 0x11223344);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset + 4,
                  &value, sizeof(value));
    g_assert_cmphex(value, ==, 0x5a5a5a5a);

    qtest_quit(qts);
}

static void test_2d_trigger_matrix(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x170000;
    const int width = 16;
    const int height = 16;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t fb[16 * 16];
    uint32_t out[16 * 16];
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    int x;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x11223344,
                            0xe0000000u + vram_offset, 64, 0);
    qtest_writel(qts, mmio + RV350_REG_DST_X, 0);
    qtest_writel(qts, mmio + RV350_REG_DST_Y, 0);

    /* DST_WIDTH triggers, but height is still zero: no fill. */
    qtest_writel(qts, mmio + RV350_REG_DST_WIDTH, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (x = 0; x < width * height; x++) {
        g_assert_cmphex(out[x], ==, 0xdeadbeef);
    }

    /* DST_HEIGHT is state only and does not trigger. */
    qtest_writel(qts, mmio + RV350_REG_DST_HEIGHT, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    for (x = 0; x < width * height; x++) {
        g_assert_cmphex(out[x], ==, 0xdeadbeef);
    }

    /* DST_WIDTH_HEIGHT is a documented trigger (width in 31:16). */
    qtest_writel(qts, mmio + RV350_REG_DST_WIDTH_HEIGHT, (8u << 16) | 8u);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0x11223344);
    g_assert_cmphex(out[8 * width + 8], ==, 0xdeadbeef);

    /* DST_WIDTH is a documented trigger once both dimensions are known. */
    for (x = 0; x < width * height; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);
    qtest_writel(qts, mmio + RV350_REG_DST_WIDTH, 4);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0x11223344);
    g_assert_cmphex(out[4], ==, 0xdeadbeef);

    /* DST_WIDTH_X carries x in 15:0 and width in 31:16. */
    for (x = 0; x < width * height; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);
    qtest_writel(qts, mmio + RV350_REG_DST_WIDTH_X, (6u << 16) | 2u);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[2], ==, 0x11223344);
    g_assert_cmphex(out[1], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static uint32_t test_rop3(uint8_t rop, uint32_t pattern,
                          uint32_t source, uint32_t dest)
{
    uint32_t out = 0;
    unsigned bit;

    for (bit = 0; bit < 32; bit++) {
        unsigned index = (((pattern >> bit) & 1u) << 2) |
                         (((source >> bit) & 1u) << 1) |
                         ((dest >> bit) & 1u);

        if ((rop >> index) & 1u) {
            out |= 1u << bit;
        }
    }
    return out;
}

static void test_2d_blit_srcopy(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t src_off = 0x200000;
    const uint32_t dst_off = 0x300000;
    const uint32_t src_base = 0xe0000000u + src_off;
    const uint32_t dst_base = 0xe0000000u + dst_off;
    const uint32_t pitch = 256;
    const int width = 64;
    const int height = 64;
    uint32_t *src = g_malloc((size_t)width * height * 4);
    uint32_t *dst = g_malloc((size_t)width * height * 4);
    uint32_t *out = g_malloc((size_t)width * height * 4);
    int x, y;

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            src[y * width + x] = 0xff000000u | ((uint32_t)y << 8) | x;
            dst[y * width + x] = 0xdeadbeef;
        }
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + src_off, src,
                   (size_t)width * height * 4);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + dst_off, dst,
                   (size_t)width * height * 4);

    rv350_2d_setup_blit(qts, 6, RV350_2D_ROP_SRCCOPY, src_base, pitch,
                        dst_base, pitch, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_X, 8);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_Y, 8);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_X, 16);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_Y, 16);
    rv350_2d_trigger(qts, 16, 16, 16, 16);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out,
                  (size_t)width * height * 4);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            bool inside = x >= 16 && x < 32 && y >= 16 && y < 32;
            uint32_t expected = inside ?
                                src[(y - 8) * width + (x - 8)] : 0xdeadbeef;
            g_assert_cmphex(out[y * width + x], ==, expected);
        }
    }

    /* Catalyst switches from packed surfaces to separate registers for DMA. */
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + dst_off, dst,
                   (size_t)width * height * 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_OFFSET,
                 src_base + 32);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_PITCH, pitch);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_OFFSET,
                 dst_base + 16);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_PITCH, pitch);
    rv350_2d_trigger(qts, 16, 16, 16, 16);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out,
                  (size_t)width * height * 4);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            bool inside = x >= 20 && x < 36 && y >= 16 && y < 32;
            uint32_t expected = inside ?
                                src[(y - 8) * width + (x - 4)] : 0xdeadbeef;

            g_assert_cmphex(out[y * width + x], ==, expected);
        }
    }

    /* SRC_TILE is independent of separate SRC_OFFSET/SRC_PITCH writes. */
    for (y = 0; y < 32; y++) {
        for (x = 0; x < 64; x++) {
            unsigned physical = (y / 8) * 1024 + (y % 8) * 64 + x;

            src[physical] = 0xff000000u | ((uint32_t)y << 8) | x;
        }
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + src_off, src,
                   (size_t)width * height * 4);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + dst_off, dst,
                   (size_t)width * height * 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_OFFSET, src_base);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_PITCH, 512);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + 0x1704, 1);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE + 0x1704), ==, 1);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_OFFSET, dst_base);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_X, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_Y, 0);
    rv350_2d_trigger(qts, 0, 0, 64, 32);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out,
                  (size_t)width * height * 4);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            uint32_t expected = y < 32 ?
                                0xff000000u | ((uint32_t)y << 8) | x :
                                0xdeadbeef;

            g_assert_cmphex(out[y * width + x], ==, expected);
        }
    }

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + dst_off, dst,
                   (size_t)width * height * 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_PITCH, 512);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + 0x1700, 1);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE + 0x1700), ==, 1);
    rv350_2d_trigger(qts, 0, 0, 64, 32);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out,
                  (size_t)width * height * 4);
    for (x = 0; x < width * height; x++) {
        unsigned row = (x / 1024) * 8 + (x % 1024) / 64;
        uint32_t expected = (x % 1024) < 512 ?
                            0xff000000u | (row << 8) | (x % 64) : 0xdeadbeef;

        g_assert_cmphex(out[x], ==, expected);
    }

    g_free(src);
    g_free(dst);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_blit_reverse(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t src_off = 0x200000;
    const uint32_t dst_off = 0x300000;
    const uint32_t src_base = 0xe0000000u + src_off;
    const uint32_t dst_base = 0xe0000000u + dst_off;
    const uint32_t pitch = 256;
    const int width = 64;
    const int height = 64;
    uint32_t *src = g_malloc((size_t)width * height * 4);
    uint32_t *dst = g_malloc((size_t)width * height * 4);
    uint32_t *out = g_malloc((size_t)width * height * 4);
    int x, y;

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            src[y * width + x] = 0xff000000u | ((uint32_t)y << 8) | x;
            dst[y * width + x] = 0xdeadbeef;
        }
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + src_off, src,
                   (size_t)width * height * 4);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + dst_off, dst,
                   (size_t)width * height * 4);

    rv350_2d_setup_blit(qts, 6, RV350_2D_ROP_SRCCOPY, src_base, pitch,
                        dst_base, pitch, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DP_CNTL, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_X, 23);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_Y, 23);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_X, 31);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_Y, 31);
    rv350_2d_trigger(qts, 31, 31, 16, 16);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out,
                  (size_t)width * height * 4);
    for (y = 16; y < 32; y++) {
        for (x = 16; x < 32; x++) {
            g_assert_cmphex(out[y * width + x], ==,
                            src[(y - 8) * width + (x - 8)]);
        }
    }
    g_assert_cmphex(out[15 * width + 15], ==, 0xdeadbeef);

    g_free(src);
    g_free(dst);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_blit_overlap(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t off = 0x400000;
    const uint32_t base = 0xe0000000u + off;
    const uint32_t pitch = 256;
    const int width = 64;
    const int height = 64;
    uint32_t *fb = g_malloc((size_t)width * height * 4);
    uint32_t expected[16 * 16];
    uint32_t *out = g_malloc((size_t)width * height * 4);
    int x, y;

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            fb[y * width + x] = 0xff000000u | ((uint32_t)y << 8) | x;
        }
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + off, fb,
                   (size_t)width * height * 4);
    for (y = 0; y < 16; y++) {
        for (x = 0; x < 16; x++) {
            expected[y * 16 + x] = fb[(y + 8) * width + (x + 8)];
        }
    }

    rv350_2d_setup_blit(qts, 6, RV350_2D_ROP_SRCCOPY, base, pitch,
                        base, pitch, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_X, 8);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_Y, 8);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_X, 16);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_Y, 16);
    rv350_2d_trigger(qts, 16, 16, 16, 16);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + off, out,
                  (size_t)width * height * 4);
    for (y = 0; y < 16; y++) {
        for (x = 0; x < 16; x++) {
            g_assert_cmphex(out[(y + 16) * width + (x + 16)], ==,
                            expected[y * 16 + x]);
        }
    }

    g_free(fb);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_blit_rop3(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t src_off = 0x200000;
    const uint32_t dst_off = 0x300000;
    const uint32_t src_base = 0xe0000000u + src_off;
    const uint32_t dst_base = 0xe0000000u + dst_off;
    const uint32_t pitch = 256;
    const int width = 64;
    const int height = 64;
    const uint8_t rop = 0xee;      /* DSo */
    const uint32_t brush = 0x00ff00ff;
    uint32_t *src = g_malloc((size_t)width * height * 4);
    uint32_t *dst = g_malloc((size_t)width * height * 4);
    uint32_t *out = g_malloc((size_t)width * height * 4);
    int x, y;

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            src[y * width + x] = 0x10203040u + (uint32_t)(y * width + x);
            dst[y * width + x] = 0x55667788u - (uint32_t)(y * width + x);
        }
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + src_off, src,
                   (size_t)width * height * 4);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + dst_off, dst,
                   (size_t)width * height * 4);

    rv350_2d_setup_blit(qts, 6, rop, src_base, pitch, dst_base, pitch,
                        brush);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_X, 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_Y, 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_X, 8);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_Y, 8);
    rv350_2d_trigger(qts, 8, 8, 8, 8);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out,
                  (size_t)width * height * 4);
    for (y = 0; y < 8; y++) {
        for (x = 0; x < 8; x++) {
            uint32_t s = src[(y + 4) * width + (x + 4)];
            uint32_t d = dst[(y + 8) * width + (x + 8)];
            uint32_t expected = test_rop3(rop, brush, s, d);
            g_assert_cmphex(out[(y + 8) * width + (x + 8)], ==, expected);
        }
    }

    g_free(src);
    g_free(dst);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_blit_formats(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t src_off = 0x500000;
    const uint32_t dst_off = 0x600000;
    const uint32_t src_base = 0xe0000000u + src_off;
    const uint32_t dst_base = 0xe0000000u + dst_off;
    const int width = 64;
    const int height = 32;
    uint8_t src8[64 * 32];
    uint8_t dst8[64 * 32];
    uint8_t out8[64 * 32];
    uint16_t src16[64 * 32];
    uint16_t dst16[64 * 32];
    uint16_t out16[64 * 32];
    uint8_t src24[64 * 32 * 3];
    uint8_t dst24[64 * 32 * 3];
    uint8_t out24[64 * 32 * 3];
    int x, y;

    memset(src8, 0x5a, sizeof(src8));
    memset(dst8, 0xa5, sizeof(dst8));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + src_off, src8, sizeof(src8));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + dst_off, dst8, sizeof(dst8));
    rv350_2d_setup_blit(qts, 2, RV350_2D_ROP_SRCCOPY, src_base, 64,
                        dst_base, 64, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_X, 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_Y, 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_X, 8);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_Y, 8);
    rv350_2d_trigger(qts, 8, 8, 8, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out8, sizeof(out8));
    g_assert_cmphex(out8[8 * 64 + 8], ==, 0x5a);
    g_assert_cmphex(out8[0], ==, 0xa5);

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            src16[y * width + x] = (uint16_t)(0x1000 + y * width + x);
            dst16[y * width + x] = 0xdead;
        }
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + src_off, src16, sizeof(src16));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + dst_off, dst16, sizeof(dst16));
    rv350_2d_setup_blit(qts, 4, RV350_2D_ROP_SRCCOPY, src_base, 128,
                        dst_base, 128, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_X, 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_Y, 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_X, 8);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_Y, 8);
    rv350_2d_trigger(qts, 8, 8, 8, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out16, sizeof(out16));
    g_assert_cmphex(out16[8 * width + 8], ==,
                    src16[4 * width + 4]);

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            size_t p = (size_t)(y * width + x) * 3;
            src24[p] = (uint8_t)(x + y);
            src24[p + 1] = (uint8_t)(x * 3 + y);
            src24[p + 2] = (uint8_t)(x + y * 5);
            dst24[p] = 0xa5;
            dst24[p + 1] = 0xa5;
            dst24[p + 2] = 0xa5;
        }
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + src_off, src24, sizeof(src24));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + dst_off, dst24, sizeof(dst24));
    rv350_2d_setup_blit(qts, 5, RV350_2D_ROP_SRCCOPY, src_base, 192,
                        dst_base, 192, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_X, 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SRC_Y, 4);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_X, 8);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DST_Y, 8);
    rv350_2d_trigger(qts, 8, 8, 8, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out24, sizeof(out24));
    g_assert_true(memcmp(out24 + ((8 * width + 8) * 3),
                         src24 + ((4 * width + 4) * 3),
                         3) == 0);

    qtest_quit(qts);
}

static void test_2d_blit_clip_bounds(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t src_off = 0x200000;
    const uint32_t dst_off = 0x300000;
    const uint32_t src_base = 0xe0000000u + src_off;
    const uint32_t dst_base = 0xe0000000u + dst_off;
    const uint32_t pitch = 256;
    const int width = 64;
    const int height = 64;
    uint32_t *src = g_malloc((size_t)width * height * 4);
    uint32_t *dst = g_malloc((size_t)width * height * 4);
    uint32_t *out = g_malloc((size_t)width * height * 4);
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    int x, y;

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            src[y * width + x] = 0xff000000u | ((uint32_t)y << 8) | x;
            dst[y * width + x] = 0xdeadbeef;
        }
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + src_off, src,
                   (size_t)width * height * 4);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + dst_off, dst,
                   (size_t)width * height * 4);

    rv350_2d_setup_blit(qts, 6, RV350_2D_ROP_SRCCOPY, src_base, pitch,
                        dst_base, pitch, 0);
    qtest_writel(qts, mmio + RV350_REG_SC_LEFT, 16);
    qtest_writel(qts, mmio + RV350_REG_SC_TOP, 16);
    qtest_writel(qts, mmio + RV350_REG_SC_RIGHT, 31);
    qtest_writel(qts, mmio + RV350_REG_SC_BOTTOM, 31);
    qtest_writel(qts, mmio + RV350_REG_SRC_X, 0);
    qtest_writel(qts, mmio + RV350_REG_SRC_Y, 0);
    qtest_writel(qts, mmio + RV350_REG_DST_X, 0);
    qtest_writel(qts, mmio + RV350_REG_DST_Y, 0);
    rv350_2d_trigger(qts, 0, 0, 32, 32);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out,
                  (size_t)width * height * 4);
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            bool inside = x >= 16 && x < 32 && y >= 16 && y < 32;
            g_assert_cmphex(out[y * width + x], ==,
                            inside ? src[y * width + x] : 0xdeadbeef);
        }
    }

    /* A source outside VRAM must not partially update the destination. */
    rv350_2d_setup_blit(qts, 6, RV350_2D_ROP_SRCCOPY, 0xde000000u, pitch,
                        dst_base, pitch, 0);
    qtest_writel(qts, mmio + RV350_REG_SRC_X, 0);
    qtest_writel(qts, mmio + RV350_REG_SRC_Y, 0);
    qtest_writel(qts, mmio + RV350_REG_DST_X, 0);
    qtest_writel(qts, mmio + RV350_REG_DST_Y, 0);
    rv350_2d_trigger(qts, 0, 0, 8, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + dst_off, out,
                  (size_t)width * height * 4);
    g_assert_cmphex(out[0], ==, 0xdeadbeef);

    g_free(src);
    g_free(dst);
    g_free(out);
    qtest_quit(qts);
}

static void test_2d_default_surface(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x150000;
    const int width = 16;
    const int height = 16;
    const size_t fb_size = (size_t)width * height * 4;
    uint32_t fb[16 * 16];
    uint32_t out[16 * 16];
    int x;

    for (x = 0; x < width * height; x++) {
        fb[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + vram_offset, fb, fb_size);

    rv350_2d_setup_default(qts, 6, RV350_2D_ROP_PATCOPY,
                           RV350_GMC_BRUSH_SOLID_COLOR, 0x55667788,
                           0xe0000000u + vram_offset, 64);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + 0x16e8, 0x1fff1fff);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SC_RIGHT, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_SC_BOTTOM, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_DP_GUI_MASTER_CNTL,
                 qtest_readl(qts, RV350_TEST_MMIO_BASE +
                             RV350_REG_DP_GUI_MASTER_CNTL) & ~8u);
    rv350_2d_trigger(qts, 0, 0, 4, 4);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + vram_offset, out, fb_size);
    g_assert_cmphex(out[0], ==, 0x55667788);
    g_assert_cmphex(out[3 * width + 3], ==, 0x55667788);
    g_assert_cmphex(out[4 * width + 4], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_2d_readback_masks(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    qtest_writel(qts, mmio + RV350_REG_DST_OFFSET, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_OFFSET), ==,
                    0xfffffff0);
    qtest_writel(qts, mmio + RV350_REG_DST_PITCH, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_PITCH), ==,
                    0x3fff);
    qtest_writel(qts, mmio + RV350_REG_DST_X, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_X), ==, 0x3fff);
    qtest_writel(qts, mmio + RV350_REG_DST_Y, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_Y), ==, 0x3fff);
    qtest_writel(qts, mmio + RV350_REG_DST_Y_X, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_Y_X), ==,
                    0x3fff3fff);
    qtest_writel(qts, mmio + RV350_REG_DST_HEIGHT_WIDTH, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_HEIGHT_WIDTH), ==,
                    0x3fff3fff);

    qtest_writel(qts, mmio + RV350_REG_SC_LEFT, 0xffffffff);
    qtest_writel(qts, mmio + RV350_REG_SC_RIGHT, 0xffffffff);
    qtest_writel(qts, mmio + RV350_REG_SC_TOP, 0xffffffff);
    qtest_writel(qts, mmio + RV350_REG_SC_BOTTOM, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_SC_LEFT), ==, 0x3fff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_SC_RIGHT), ==, 0x3fff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_SC_TOP), ==, 0x3fff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_SC_BOTTOM), ==, 0x3fff);

    qtest_writel(qts, mmio + RV350_REG_DEFAULT_OFFSET, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DEFAULT_OFFSET), ==,
                    0xfffffff0);
    qtest_writel(qts, mmio + RV350_REG_DEFAULT_PITCH, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DEFAULT_PITCH), ==,
                    0x3fff);
    qtest_writel(qts, mmio + RV350_REG_DP_WRITE_MASK, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DP_WRITE_MASK), ==,
                    0xffffffff);
    qtest_writel(qts, mmio + RV350_REG_DP_GUI_MASTER_CNTL, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DP_GUI_MASTER_CNTL),
                    ==, 0xffffffff);
    qtest_writel(qts, mmio + RV350_REG_DST_PITCH_OFFSET, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_DST_PITCH_OFFSET), ==,
                    0xffffffff);

    qtest_quit(qts);
}

static void test_2d_reset_stale(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t vram_offset = 0x160000;
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    uint32_t sentinel = 0xdeadbeef;
    uint32_t value;
    QDict *resp;

    rv350_2d_setup_combined(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x11223344,
                            0xe0000000u + vram_offset, 64, 0);
    rv350_2d_trigger(qts, 0, 0, 4, 4);

    resp = qtest_qmp(qts, "{'execute': 'system_reset'}");
    qobject_unref(resp);
    qtest_qmp_eventwait(qts, "RESET");
    rv350_map_bars(qts);

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, &sentinel, sizeof(sentinel));
    qtest_writel(qts, mmio + RV350_REG_DST_HEIGHT_WIDTH, (8u << 16) | 8u);
    qtest_memread(qts, RV350_TEST_VRAM_BASE, &value, sizeof(value));
    g_assert_cmphex(value, ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_2d_vram_last_byte_8bpp(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t addr = RV350_TEST_VRAM_BASE + 0x7fffff0;
    uint8_t sentinel[16];
    uint8_t out[16];

    memset(sentinel, 0x5a, sizeof(sentinel));
    rv350_memwrite(qts, addr, sentinel, sizeof(sentinel));

    rv350_2d_setup_separate(qts, 2, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0xab,
                            0xe7fffff0u, 16);
    rv350_2d_trigger(qts, 0, 0, 17, 1);
    qtest_memread(qts, addr, out, sizeof(out));
    g_assert_cmphex(out[0], ==, 0x5a);
    g_assert_cmphex(out[15], ==, 0x5a);

    rv350_2d_trigger(qts, 0, 0, 16, 1);
    qtest_memread(qts, addr, out, sizeof(out));
    g_assert_cmphex(out[0], ==, 0xab);
    g_assert_cmphex(out[15], ==, 0xab);

    qtest_quit(qts);
}

static void test_2d_rect_prevalidate(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t addr = RV350_TEST_VRAM_BASE + 0x7fff000;
    uint32_t sentinel = 0x5a5a5a5a;
    uint32_t value;

    rv350_memwrite(qts, addr, &sentinel, sizeof(sentinel));

    /*
     * Row 0 is inside VRAM, row 1 starts exactly past the end.  The whole
     * rectangle must be rejected without writing row 0.
     */
    rv350_2d_setup_separate(qts, 6, RV350_2D_ROP_PATCOPY,
                            RV350_GMC_BRUSH_SOLID_COLOR, 0x11223344,
                            0xe7fff000u, 4096);
    rv350_2d_trigger(qts, 0, 0, 16, 2);
    qtest_memread(qts, addr, &value, sizeof(value));
    g_assert_cmphex(value, ==, 0x5a5a5a5a);

    qtest_quit(qts);
}

static void rv350_cp_append0(uint32_t *ring, int *n, uint32_t reg,
                             uint32_t value)
{
    ring[(*n)++] = ((reg >> 2) & 0x1fffu) | (1u << 15);
    ring[(*n)++] = value;
}

static void rv350_cp_append3(uint32_t *ring, int *n, uint32_t op,
                             const uint32_t *payload, int count)
{
    int i;

    ring[(*n)++] = 0xc0000000u | (op << 8) | ((uint32_t)(count - 1) << 16);
    for (i = 0; i < count; i++) {
        ring[(*n)++] = payload[i];
    }
}

static void rv350_cp_setup(QTestState *qts, uint32_t ring_base,
                           uint32_t ring_cntl, uint32_t rptr_addr)
{
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    qtest_writel(qts, mmio + RV350_REG_CP_RB_BASE, ring_base);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_CNTL, ring_cntl);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_RPTR_ADDR, rptr_addr);
    qtest_writel(qts, mmio + RV350_REG_CP_CSQ_CNTL, 4u << 28);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_RPTR_WR, 0);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, 0);
}

static void rv350_cp_add_fill(uint32_t *ring, int *n, uint32_t base,
                              uint32_t pitch, int x, int y, int w, int h)
{
    rv350_cp_append0(ring, n, RV350_REG_DP_GUI_MASTER_CNTL,
                     RV350_GMC_DST_PITCH_OFFSET_CNTL |
                     RV350_GMC_BRUSH_SOLID_COLOR |
                     (6u << 8) | (RV350_2D_ROP_PATCOPY << 16));
    rv350_cp_append0(ring, n, RV350_REG_DST_PITCH_OFFSET,
                     ((pitch / 64) << 22) | (base >> 10));
    rv350_cp_append0(ring, n, RV350_REG_DP_BRUSH_FRGD_CLR, 0x11223344);
    rv350_cp_append0(ring, n, RV350_REG_DP_WRITE_MASK, 0xffffffff);
    rv350_cp_append0(ring, n, RV350_REG_DP_CNTL,
                     RV350_DP_X_LEFT_TO_RIGHT | RV350_DP_Y_TOP_TO_BOTTOM);
    rv350_cp_append0(ring, n, RV350_REG_SC_LEFT, 0);
    rv350_cp_append0(ring, n, RV350_REG_SC_TOP, 0);
    rv350_cp_append0(ring, n, RV350_REG_SC_RIGHT, 0x3fff);
    rv350_cp_append0(ring, n, RV350_REG_SC_BOTTOM, 0x3fff);
    rv350_cp_append0(ring, n, RV350_REG_DST_X, x);
    rv350_cp_append0(ring, n, RV350_REG_DST_Y, y);
    rv350_cp_append0(ring, n, RV350_REG_DST_HEIGHT_WIDTH,
                     ((uint32_t)h << 16) | (uint32_t)w);
}

static void test_cp_ring_fill(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1000000;
    const uint32_t fill_off = 0x1002000;
    const uint32_t rptr_off = 0x1001000;
    const uint32_t ring_base = 0xe0000000u + ring_off;
    const uint32_t fill_base = 0xe0000000u + fill_off;
    const uint32_t rptr_addr = 0xe0000000u + rptr_off;
    uint32_t ring[128];
    uint32_t sentinel[16 * 16];
    uint32_t out[16 * 16];
    uint32_t rptr;
    int n = 0, x;

    for (x = 0; x < 16 * 16; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + fill_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_fill(ring, &n, fill_base, 64, 2, 3, 8, 8);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring,
                   (size_t)n * 4);

    rv350_cp_setup(qts, ring_base, 4, rptr_addr);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, n);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + fill_off, out, sizeof(out));
    g_assert_cmphex(out[3 * 16 + 2], ==, 0x11223344);
    g_assert_cmphex(out[10 * 16 + 9], ==, 0x11223344);
    g_assert_cmphex(out[11 * 16 + 9], ==, 0xdeadbeef);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rptr_off, &rptr, sizeof(rptr));
    g_assert_cmphex(rptr, ==, (uint32_t)n);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_CP_RB_RPTR), ==, (uint32_t)n);

    /* PCI RPTR writeback bypasses GPU/GART translation. */
    qtest_writel(qts, 0x300000, 0xdeadbeef);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_AIC_PT_BASE, 0x200000);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_AIC_LO_ADDR, 0xe8000000);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_AIC_HI_ADDR, 0xe8000fff);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_AIC_CNTL, 1);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_RPTR_ADDR,
                 0x300000);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, n);
    g_assert_cmphex(qtest_readl(qts, 0x300000), ==, (uint32_t)n);
    qtest_writel(qts, 0x300000, 0xdeadbeef);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_CNTL,
                 4 | (1u << 27));
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, n);
    g_assert_cmphex(qtest_readl(qts, 0x300000), ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_cp_ring_wrap(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1100000;
    const uint32_t ring_base = 0xe0000000u + ring_off;
    uint32_t ring[16];
    const uint32_t value = 0xcafebabe;
    int x;

    for (x = 0; x < 16; x++) {
        ring[x] = 0x80000000u;  /* packet 2 / NOP */
    }
    ring[15] = ((RV350_REG_BIOS_0 >> 2) & 0x1fffu) | (1u << 15);
    ring[0] = value;
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring, sizeof(ring));

    rv350_cp_setup(qts, ring_base, 3, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_RPTR_WR, 15);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, 1);

    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_BIOS_0), ==, value);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_CP_RB_RPTR), ==, 1);

    qtest_quit(qts);
}

static void test_cp_ib_fill(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ib_off = 0x1200000;
    const uint32_t fill_off = 0x1202000;
    const uint32_t ib_base = 0xe0000000u + ib_off;
    const uint32_t fill_base = 0xe0000000u + fill_off;
    uint32_t ib[128];
    uint32_t sentinel[16 * 16];
    uint32_t out[16 * 16];
    int n = 0, x;

    for (x = 0; x < 16 * 16; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + fill_off, sentinel,
                   sizeof(sentinel));
    rv350_cp_add_fill(ib, &n, fill_base, 64, 4, 4, 8, 8);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ib_off, ib, (size_t)n * 4);

    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_IB_BASE, ib_base);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_IB_BUFSZ, n);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + fill_off, out, sizeof(out));
    g_assert_cmphex(out[4 * 16 + 4], ==, 0x11223344);
    g_assert_cmphex(out[0], ==, 0xdeadbeef);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_CP_IB_BUFSZ), ==, 0);

    qtest_quit(qts);
}

static void test_cp_ring_ib_complete(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1300000;
    const uint32_t ib_off = 0x1320000;
    const uint32_t fill_off = 0x1322000;
    const uint32_t ring_base = 0xe0000000u + ring_off;
    const uint32_t ib_base = 0xe0000000u + ib_off;
    const uint32_t fill_base = 0xe0000000u + fill_off;
    uint32_t ring[16];
    uint32_t ib[128];
    uint32_t sentinel[16 * 16];
    uint32_t out[16 * 16];
    int nr = 0, ni = 0, x;

    for (x = 0; x < 16 * 16; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + fill_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_fill(ib, &ni, fill_base, 64, 4, 4, 8, 8);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ib_off, ib,
                   (size_t)ni * 4);
    rv350_cp_append0(ring, &nr, RV350_REG_CP_IB_BASE, ib_base);
    rv350_cp_append0(ring, &nr, RV350_REG_CP_IB_BUFSZ, ni);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring,
                   (size_t)nr * 4);

    rv350_cp_setup(qts, ring_base, 2, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, nr);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + fill_off, out, sizeof(out));
    g_assert_cmphex(out[4 * 16 + 4], ==, 0x11223344);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_CP_IB_BUFSZ), ==, 0);

    qtest_quit(qts);
}

static void test_cp_gart_ring(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t pte_addr = 0x200000;
    const uint32_t ring_phys = 0x300000;
    const uint32_t value = 0x12345678;
    uint32_t ring[2];
    uint32_t pte = ring_phys;
    const uint64_t mmio = RV350_TEST_MMIO_BASE;

    ring[0] = ((RV350_REG_BIOS_0 >> 2) & 0x1fffu) | (1u << 15);
    ring[1] = value;
    rv350_memwrite(qts, pte_addr, &pte, sizeof(pte));
    rv350_memwrite(qts, ring_phys, ring, sizeof(ring));

    qtest_writel(qts, mmio + RV350_REG_AIC_PT_BASE, pte_addr);
    qtest_writel(qts, mmio + RV350_REG_AIC_LO_ADDR, 0xe8000000u);
    qtest_writel(qts, mmio + RV350_REG_AIC_HI_ADDR, 0xe8000fffu);
    qtest_writel(qts, mmio + RV350_REG_AIC_CNTL, 1);

    rv350_cp_setup(qts, 0xe8000000u, 1, 0);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, 2);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_BIOS_0), ==, value);

    qtest_quit(qts);
}

static void test_cp_hostdata(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint32_t rb = RV350_TEST_VRAM_BASE + 0x10000;
    const uint32_t dst = RV350_TEST_VRAM_BASE + 0x20000;
    const uint32_t po = (2u << 22) | (dst >> 10);
    const uint32_t width = 21, height = 233, pixels = width * height;
    g_autofree uint32_t *ring = g_new0(uint32_t, pixels + 64);
    uint32_t i;
    int n = 0;

    /* A single 4900-dword HOSTDATA_BLT, followed by a fence. */
    ring[n++] = 0xc0009400 | ((pixels + 6) << 16);
    ring[n++] = 0x53cc36f2;
    ring[n++] = po;
    n += 3; /* Source colours, destination origin. */
    ring[n++] = (height << 16) | width;
    ring[n++] = pixels;
    for (i = 0; i < pixels; i++) {
        ring[n++] = 0x12340000 | i;
    }
    rv350_cp_append0(ring, &n, 0x15f0, 0x12345);
    rv350_memwrite(qts, rb, ring, n * 4);
    rv350_cp_setup(qts, rb, 12, 0);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, 4096);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_CP_RB_RPTR), ==, 0);
    g_assert_cmphex(qtest_readl(qts, dst), ==, 0);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, n);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_CP_RB_RPTR), ==, n);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x15f0), ==, 0x12345);
    g_assert_cmphex(qtest_readl(qts, dst), ==, 0x12340000);
    g_assert_cmphex(qtest_readl(qts, dst + (height - 1) * 128 + 80), ==,
                    0x12340000 | (pixels - 1));

    /* Two three-bit rows (101, 010), with transparent background. */
    rv350_cp_append3(ring, &n, 0x94, (const uint32_t[]) {
        0x53cc16f2, po, 0xff4488cc, 0, 0, 0, 0,
    }, 7);
    rv350_cp_append3(ring, &n, 0x19, (const uint32_t[]) {
        0, (2u << 16) | 3, 0xa8,
    }, 3);
    rv350_memwrite(qts, rb, ring, n * 4);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, n);
    g_assert_cmphex(qtest_readl(qts, dst), ==, 0xff4488cc);
    g_assert_cmphex(qtest_readl(qts, dst + 4), ==, 0x12340001);
    g_assert_cmphex(qtest_readl(qts, dst + 128), ==, 0x12340015);
    g_assert_cmphex(qtest_readl(qts, dst + 132), ==, 0xff4488cc);

    /* Masked bitmap transfer: D & ~S, as used by Catalyst HOSTDATA. */
    rv350_cp_append3(ring, &n, 0x94, (const uint32_t[]) {
        0x532236f2, po, 0, 0, 0, (1u << 16) | 1, 1, 0x00ff00ff,
    }, 8);
    rv350_memwrite(qts, rb, ring, n * 4);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, n);
    g_assert_cmphex(qtest_readl(qts, dst), ==, 0xff008800);
    g_assert_cmphex(qtest_readl(qts, dst + 4), ==, 0x12340001);

    /* HOST_BYTEALIGN: three 16-bit pixels per row, without dword padding. */
    qtest_writew(qts, dst + 4 * 128 + 6, 0xa55a);
    qtest_writew(qts, dst + 5 * 128 + 6, 0xa55a);
    rv350_cp_append3(ring, &n, 0x94, (const uint32_t[]) {
        0x54cc34f2, po, 0, 0, 4u << 16, (2u << 16) | 3, 3,
        0x22221111, 0x44443333, 0x66665555,
    }, 10);
    rv350_memwrite(qts, rb, ring, n * 4);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, n);
    g_assert_cmphex(qtest_readl(qts, dst + 4 * 128), ==, 0x22221111);
    g_assert_cmphex(qtest_readl(qts, dst + 4 * 128 + 4), ==, 0xa55a3333);
    g_assert_cmphex(qtest_readl(qts, dst + 5 * 128), ==, 0x55554444);
    g_assert_cmphex(qtest_readl(qts, dst + 5 * 128 + 4), ==, 0xa55a6666);
    qtest_quit(qts);
}

static void test_cp_trans_bitblt(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint32_t rb = RV350_TEST_VRAM_BASE + 0x10000;
    const uint32_t dst = RV350_TEST_VRAM_BASE + 0x20000;
    const uint32_t src = RV350_TEST_VRAM_BASE + 0x30000;
    const uint32_t ring[] = {
        0xc00a9c00, 0x02cc36fb,
        (2u << 22) | (src >> 10), (2u << 22) | (dst >> 10),
        (3u << 16) | 2, (5u << 16) | 5,
        0x01000004, 0x005a7edc, 0,
        0, (2u << 16) | 3, (3u << 16) | 2,
    };
    unsigned x, y;

    for (y = 0; y < 6; y++) {
        for (x = 0; x < 7; x++) {
            qtest_writel(qts, dst + y * 128 + x * 4, 0xff112233);
        }
    }
    for (y = 0; y < 2; y++) {
        qtest_writel(qts, src + y * 128, 0xff5a7edc);
        qtest_writel(qts, src + y * 128 + 4, 0xffabcdef);
        qtest_writel(qts, src + y * 128 + 8, 0xff123456);
    }
    qtest_writel(qts, mmio + 0x15cc, 0x00ffffff);
    qtest_writel(qts, mmio + 0x16cc, 0xffffffff);
    rv350_memwrite(qts, rb, ring, sizeof(ring));
    rv350_cp_setup(qts, rb, 8, 0);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, ARRAY_SIZE(ring));

    for (y = 0; y < 6; y++) {
        for (x = 0; x < 7; x++) {
            uint32_t expected = 0xff112233;

            if (y >= 3 && y <= 4 && x == 3) {
                expected = 0xffabcdef;
            } else if (y >= 3 && y <= 4 && x == 4) {
                expected = 0xff123456;
            }
            g_assert_cmphex(qtest_readl(qts, dst + y * 128 + x * 4), ==,
                            expected);
        }
    }
    g_assert_cmphex(qtest_readl(qts, mmio + 0x15c0), ==, 0x01000004);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x15c4), ==, 0x005a7edc);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x15c8), ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x15cc), ==, 0x00ffffff);
    qtest_quit(qts);
}

static void test_cp_resync(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const uint32_t ring_base = RV350_TEST_VRAM_BASE + 0x1000;
    const uint32_t wb = 0x300000;
    /* Catalyst submits a 64-bit fence as two RESYNC / DC_FINISH pairs. */
    const uint32_t ring[] = {
        (1u << 16) | (0x0778 >> 2), 0, 0x12345678,
        0x4e4c >> 2, 3, /* Flush only. */
        0x4e4c >> 2, 0x13,
        (1u << 16) | (0x0778 >> 2), 1, 0,
        0x4e4c >> 2, 0x10,
    };

    qtest_writel(qts, 0x200000, wb);
    qtest_writel(qts, mmio + RV350_REG_AIC_PT_BASE, 0x200000);
    qtest_writel(qts, mmio + RV350_REG_AIC_LO_ADDR, 0xe8000000);
    qtest_writel(qts, mmio + RV350_REG_AIC_HI_ADDR, 0xe8000fff);
    qtest_writel(qts, mmio + RV350_REG_AIC_CNTL, 1);
    qtest_writel(qts, mmio + 0x0774, 0xe8000000);
    qtest_writel(qts, mmio + 0x0770, 3);
    qtest_writel(qts, wb, 1);
    qtest_writel(qts, wb + 4, 0xdeadbeef);
    rv350_memwrite(qts, ring_base, ring, sizeof(ring));
    rv350_cp_setup(qts, ring_base, 4, 0);

    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, 5);
    g_assert_cmphex(qtest_readl(qts, wb), ==, 1);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, 10);
    g_assert_cmphex(qtest_readl(qts, wb), ==, 0x12345678);
    g_assert_cmphex(qtest_readl(qts, wb + 4), ==, 0xdeadbeef);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, ARRAY_SIZE(ring));
    g_assert_cmphex(qtest_readl(qts, wb + 4), ==, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x15e0), ==, 0x12345678);

    /* A finish without another RESYNC must not replay the previous fence. */
    qtest_writel(qts, mmio + 0x15e4, 23);
    qtest_writel(qts, mmio + 0x4e4c, 0x10);
    g_assert_cmphex(qtest_readl(qts, wb + 4), ==, 23);
    qtest_quit(qts);
}

static void test_cp_errors(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1300000;
    const uint32_t ring_base = 0xe0000000u + ring_off;
    uint32_t ring[8] = { 0 };
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    int n = 0;

    /* Unknown Packet3 must be consumed and reported, not executed. */
    rv350_cp_append3(ring, &n, 0x7f, (const uint32_t[]){ 0 }, 1);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring,
                   (size_t)n * 4);
    rv350_cp_setup(qts, ring_base, 2, 0);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, n);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_CP_RB_RPTR), ==,
                    (uint32_t)n);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_BIOS_0), ==, 0);

    /* Invalid ring base must fault without corrupting VRAM or crashing. */
    qtest_writel(qts, mmio + RV350_REG_CP_RB_BASE, 0xde000000u);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_RPTR_WR, 0);
    qtest_writel(qts, mmio + RV350_REG_CP_RB_WPTR, 4);
    g_assert_cmphex(qtest_readl(qts, mmio + RV350_REG_BIOS_0), ==, 0);

    qtest_quit(qts);
}

static uint32_t rv350_float_bits(float value)
{
    uint32_t bits;

    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static void rv350_cp_add_3d_state(uint32_t *ring, int *n, uint32_t color_base,
                                  uint32_t pitch)
{
    rv350_cp_append0(ring, n, RV350_REG_VAP_CNTL_STATUS, 1u << 8);
    rv350_cp_append0(ring, n, RV350_REG_VAP_OUTPUT_VTX_FMT_0, 3);
    rv350_cp_append0(ring, n, RV350_REG_VAP_PROG_STREAM_CNTL_0, 0x22050002);
    rv350_cp_append0(ring, n, RV350_REG_VAP_VTE_CNTL, 1u << 8);
    rv350_cp_append0(ring, n, RV350_REG_VAP_VTX_SIZE, 4);
    rv350_cp_append0(ring, n, RV350_REG_RB3D_COLOROFFSET0, color_base);
    rv350_cp_append0(ring, n, RV350_REG_RB3D_COLORPITCH0,
                     (6u << 21) | (pitch / 4));
}

static void rv350_test_run_ring(QTestState *qts, uint32_t *ring, int n,
                                uint32_t ring_off, uint32_t ring_cntl)
{
    const uint32_t ring_base = 0xe0000000u + ring_off;

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring,
                   (size_t)n * 4);
    rv350_cp_setup(qts, ring_base, ring_cntl, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, n);
}

static uint32_t rv350_test_pvs_dst(unsigned op, unsigned idx,
                                   unsigned mask, unsigned cls)
{
    return (op & 0x3fu) | ((cls & 0xfu) << 8) | ((idx & 0x7fu) << 13) |
           ((mask & 0xfu) << 20);
}

static uint32_t rv350_test_pvs_src(unsigned idx, unsigned sx, unsigned sy,
                                   unsigned sz, unsigned sw, unsigned cls)
{
    return ((idx & 0xffu) << 5) | (sx << 13) | (sy << 16) |
           (sz << 19) | (sw << 22) | (cls & 3u);
}

typedef struct RV350TestAlu {
    uint32_t rgb_addr;
    uint32_t alpha_addr;
    uint32_t rgb_inst;
    uint32_t alpha_inst;
} RV350TestAlu;

#define RV350_TEST_SRC_CONST(i) ((i) | 0x20u)

static RV350TestAlu rv350_test_alu_mov_out(unsigned src)
{
    RV350TestAlu a = { 0 };

    a.rgb_addr = src | (7u << 26);
    a.alpha_addr = src | (1u << 24);
    a.rgb_inst = 0 | (0u << 7) | (20u << 14) | (5u << 23);
    a.alpha_inst = 9u | (9u << 7) | (16u << 14) | (3u << 23);
    return a;
}

static RV350TestAlu rv350_test_alu_mov_temp(unsigned src, unsigned dst)
{
    RV350TestAlu a = { 0 };

    a.rgb_addr = src | ((dst & 31u) << 18) | (7u << 23);
    a.alpha_addr = src | ((dst & 31u) << 18) | (1u << 23);
    a.rgb_inst = 0 | (0u << 7) | (20u << 14) | (5u << 23);
    a.alpha_inst = 9u | (9u << 7) | (16u << 14) | (3u << 23);
    return a;
}

static RV350TestAlu rv350_test_alu_mad_const(void)
{
    RV350TestAlu a = { 0 };
    uint32_t s0 = RV350_TEST_SRC_CONST(0);
    uint32_t s1 = RV350_TEST_SRC_CONST(1);
    uint32_t s2 = RV350_TEST_SRC_CONST(2);

    a.rgb_addr = s0 | (s1 << 6) | (s2 << 12) | (7u << 26);
    a.alpha_addr = s0 | (s1 << 6) | (s2 << 12) | (1u << 24);
    a.rgb_inst = 0 | (4u << 7) | (8u << 14) | (0u << 23);
    a.alpha_inst = 9u | (10u << 7) | (11u << 14) | (0u << 23);
    return a;
}

static uint32_t rv350_test_pack_float24(float f)
{
    union {
        float f;
        uint32_t u;
    } v = { f };
    int e;
    float m;
    uint32_t r = 0;

    if (f == 0.0f) {
        return 0;
    }
    m = frexpf(f, &e);
    if (m < 0) {
        r |= 1u << 23;
    }
    r |= (uint32_t)(e + 62) << 16;
    r |= (v.u & 0x7fffffu) >> 7;
    return r;
}

static void rv350_test_load_fs(uint32_t *ring, int *n,
                               const RV350TestAlu *alu, unsigned nalu,
                               const uint32_t *tex, unsigned ntex)
{
    unsigned i;

    rv350_cp_append0(ring, n, RV350_REG_US_CONFIG,
                     ntex ? (1u << 3) : 0);
    rv350_cp_append0(ring, n, RV350_REG_US_PIXSIZE, 4);
    rv350_cp_append0(ring, n, RV350_REG_US_CODE_OFFSET,
                     ((nalu - 1u) << 6) | ((ntex ? ntex - 1u : 0u) << 18));
    for (i = 0; i < 3; i++) {
        rv350_cp_append0(ring, n, RV350_REG_US_CODE_ADDR_0 + i * 4u, 0);
    }
    rv350_cp_append0(ring, n, RV350_REG_US_CODE_ADDR_0 + 12,
                     ((nalu - 1u) << 6) | ((ntex ? ntex - 1u : 0u) << 17));
    for (i = 0; i < nalu; i++) {
        rv350_cp_append0(ring, n, RV350_REG_US_ALU_RGB_INST_0 + i * 4u,
                         alu[i].rgb_inst);
        rv350_cp_append0(ring, n, RV350_REG_US_ALU_RGB_ADDR_0 + i * 4u,
                         alu[i].rgb_addr);
        rv350_cp_append0(ring, n, RV350_REG_US_ALU_ALPHA_INST_0 + i * 4u,
                         alu[i].alpha_inst);
        rv350_cp_append0(ring, n, RV350_REG_US_ALU_ALPHA_ADDR_0 + i * 4u,
                         alu[i].alpha_addr);
    }
    for (i = 0; i < ntex; i++) {
        rv350_cp_append0(ring, n, RV350_REG_US_TEX_INST_0 + i * 4u, tex[i]);
    }
}

static void rv350_test_pvs_upload(uint32_t *ring, int *n, uint32_t at,
                                  const uint32_t *data, unsigned ndw)
{
    unsigned i;

    rv350_cp_append0(ring, n, RV350_REG_VAP_PVS_UPLOAD_ADDR, at);
    for (i = 0; i < ndw; i++) {
        rv350_cp_append0(ring, n, RV350_REG_VAP_PVS_UPLOAD_DATA, data[i]);
    }
}

static void test_cp_packet1_packet2(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1700000;
    const uint32_t ring_base = 0xe0000000u + ring_off;
    uint32_t ring[16];
    int n = 0;

    ring[n++] = ((RV350_REG_BIOS_0 >> 2) & 0x1fffu) | (1u << 16);
    ring[n++] = 0x11111111;
    ring[n++] = 0x22222222;

    ring[n++] = 0x40000000u |
                (((RV350_REG_BIOS_0 + 8) >> 2) & 0x7ffu) |
                ((((RV350_REG_BIOS_0 + 12) >> 2) & 0x7ffu) << 11);
    ring[n++] = 0x33333333;
    ring[n++] = 0x44444444;
    ring[n++] = 0x80000000u;    /* Packet 2 */

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring,
                   (size_t)n * 4);
    rv350_cp_setup(qts, ring_base, 4, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, n);

    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_BIOS_0), ==, 0x11111111);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_BIOS_0 + 4), ==, 0x22222222);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_BIOS_0 + 8), ==, 0x33333333);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_BIOS_0 + 12), ==, 0x44444444);

    qtest_quit(qts);
}

static void test_cp_wait_for_idle(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1920000;
    const uint32_t ring_base = 0xe0000000u + ring_off;
    uint32_t ring[8];
    uint32_t wait = 0;
    int n = 0;

    rv350_cp_append3(ring, &n, 0x26, &wait, 1);
    rv350_cp_append0(ring, &n, RV350_REG_BIOS_0, 0x12345678);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring,
                   (size_t)n * 4);
    rv350_cp_setup(qts, ring_base, 3, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, n);

    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_BIOS_0), ==, 0x12345678);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_CP_RB_RPTR), ==, (uint32_t)n);

    qtest_quit(qts);
}

static void test_3d_triangle_embedded(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1600000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t ring_base = 0xe0000000u + ring_off;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[13];
    uint32_t red = 0xffff0000;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    /* count 3, embedded vertex walk, triangle primitive */
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = 0;
    payload[4] = red;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = 0;
    payload[8] = red;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = 0;
    payload[12] = red;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring,
                   (size_t)n * 4);
    rv350_cp_setup(qts, ring_base, 6, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, n);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, red);
    g_assert_cmphex(out[5 * 64 + 5], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_3d_triangle_vbptr(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1600000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t pos_off = 0x1500000;
    const uint32_t col_off = 0x1501000;
    const uint32_t ring_base = 0xe0000000u + ring_off;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t pos_base = 0xe0000000u + pos_off;
    const uint32_t col_base = 0xe0000000u + col_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t pos[9];
    uint32_t col[3] = { 0xffff0000, 0xffff0000, 0xffff0000 };
    uint32_t load[4];
    uint32_t draw;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    pos[0] = rv350_float_bits(10.0f);
    pos[1] = rv350_float_bits(10.0f);
    pos[2] = 0;
    pos[3] = rv350_float_bits(50.0f);
    pos[4] = rv350_float_bits(10.0f);
    pos[5] = 0;
    pos[6] = rv350_float_bits(10.0f);
    pos[7] = rv350_float_bits(50.0f);
    pos[8] = 0;
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + pos_off, pos, sizeof(pos));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + col_off, col, sizeof(col));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    load[0] = 2;                    /* two vertex arrays */
    load[1] = 0x01010303u;          /* stream 0: 3/3, stream 1: 1/1 */
    load[2] = pos_base;
    load[3] = col_base;
    rv350_cp_append3(ring, &n, 0x2f, load, 4);
    draw = (3u << 16) | (2u << 4) | 4u;  /* count 3, vertex list, triangles */
    rv350_cp_append3(ring, &n, 0x34, &draw, 1);

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring,
                   (size_t)n * 4);
    rv350_cp_setup(qts, ring_base, 6, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, n);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xffff0000);
    g_assert_cmphex(out[5 * 64 + 5], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_3d_tcl_reject(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1600000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t ring_base = 0xe0000000u + ring_off;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[13];
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    /* Clear TCL bypass: the shader path is intentionally unsupported. */
    rv350_cp_append0(ring, &n, RV350_REG_VAP_CNTL_STATUS, 0);
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    for (x = 1; x < 13; x++) {
        payload[x] = 0;
    }
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring,
                   (size_t)n * 4);
    rv350_cp_setup(qts, ring_base, 6, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, n);

    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[0], ==, 0xdeadbeef);
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_3d_display(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1600000;
    const uint32_t ring_base = 0xe0000000u + ring_off;
    const uint32_t rt_base = 0xe0000000u;
    uint32_t ring[256];
    uint32_t payload[13];
    uint32_t red = 0xffff0000;
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-3d-display.ppm", NULL);
    int n = 0;

    rv350_cp_add_3d_state(ring, &n, rt_base, 2560);
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(0.0f);
    payload[2] = rv350_float_bits(0.0f);
    payload[3] = 0;
    payload[4] = red;
    payload[5] = rv350_float_bits(639.0f);
    payload[6] = rv350_float_bits(0.0f);
    payload[7] = 0;
    payload[8] = red;
    payload[9] = rv350_float_bits(0.0f);
    payload[10] = rv350_float_bits(479.0f);
    payload[11] = 0;
    payload[12] = red;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + ring_off, ring,
                   (size_t)n * 4);
    rv350_cp_setup(qts, ring_base, 6, 0);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_CP_RB_WPTR, n);

    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, 0, 640);
    rv350_check_screendump_at(qts, path, 640, 480, 200, 100,
                              0xff, 0x00, 0x00);

    g_free(path);
    qtest_quit(qts);
}

static void test_3d_vertex_byte_normalize(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1800000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t pos_off = 0x1500000;
    const uint32_t col_off = 0x1501000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t pos_base = 0xe0000000u + pos_off;
    const uint32_t col_base = 0xe0000000u + col_off;
    uint32_t ring[128];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t pos[9];
    uint32_t col[3] = { 0xff0000ff, 0xff0000ff, 0xff0000ff };
    uint32_t load[4];
    uint32_t draw;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    pos[0] = rv350_float_bits(10.0f);
    pos[1] = rv350_float_bits(10.0f);
    pos[2] = 0;
    pos[3] = rv350_float_bits(50.0f);
    pos[4] = rv350_float_bits(10.0f);
    pos[5] = 0;
    pos[6] = rv350_float_bits(10.0f);
    pos[7] = rv350_float_bits(50.0f);
    pos[8] = 0;
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + pos_off, pos, sizeof(pos));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + col_off, col, sizeof(col));

    rv350_cp_append0(ring, &n, RV350_REG_VAP_CNTL_STATUS, 1u << 8);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_OUTPUT_VTX_FMT_0, 3);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_PROG_STREAM_CNTL_0,
                     0xa2040002u);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTX_SIZE, 4);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLOROFFSET0, rt_base);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLORPITCH0,
                     (6u << 21) | 64);
    load[0] = 2;
    load[1] = 0x01010303u;
    load[2] = pos_base;
    load[3] = col_base;
    rv350_cp_append3(ring, &n, 0x2f, load, 4);
    draw = (3u << 16) | (2u << 4) | 4u;
    rv350_cp_append3(ring, &n, 0x34, &draw, 1);

    rv350_test_run_ring(qts, ring, n, ring_off, 6);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xffff0000);
    g_assert_cmphex(out[5 * 64 + 5], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_3d_vertex_swizzle(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1810000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t pos_off = 0x1500000;
    const uint32_t col_off = 0x1501000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t pos_base = 0xe0000000u + pos_off;
    const uint32_t col_base = 0xe0000000u + col_off;
    uint32_t ring[128];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t pos[9];
    uint32_t col[12];
    uint32_t load[4];
    uint32_t draw;
    uint8_t *pixel;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    pos[0] = rv350_float_bits(10.0f);
    pos[1] = rv350_float_bits(10.0f);
    pos[2] = 0;
    pos[3] = rv350_float_bits(50.0f);
    pos[4] = rv350_float_bits(10.0f);
    pos[5] = 0;
    pos[6] = rv350_float_bits(10.0f);
    pos[7] = rv350_float_bits(50.0f);
    pos[8] = 0;
    for (x = 0; x < 3; x++) {
        col[x * 4 + 0] = rv350_float_bits(0.1f);
        col[x * 4 + 1] = rv350_float_bits(0.2f);
        col[x * 4 + 2] = rv350_float_bits(0.3f);
        col[x * 4 + 3] = rv350_float_bits(0.4f);
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + pos_off, pos, sizeof(pos));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + col_off, col, sizeof(col));

    rv350_cp_append0(ring, &n, RV350_REG_VAP_CNTL_STATUS, 1u << 8);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_OUTPUT_VTX_FMT_0, 3);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_PROG_STREAM_CNTL_0,
                     0x22030002u);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_PROG_STREAM_CNTL_EXT_0,
                     0xf0d10000u);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTX_SIZE, 7);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLOROFFSET0, rt_base);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLORPITCH0,
                     (6u << 21) | 64);
    load[0] = 2;
    load[1] = 0x04040303u;
    load[2] = pos_base;
    load[3] = col_base;
    rv350_cp_append3(ring, &n, 0x2f, load, 4);
    draw = (3u << 16) | (2u << 4) | 4u;
    rv350_cp_append3(ring, &n, 0x34, &draw, 1);

    rv350_test_run_ring(qts, ring, n, ring_off, 6);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    pixel = (uint8_t *)&out[20 * 64 + 20];
    g_assert_cmpint(abs(pixel[0] - 102), <=, 1);  /* B = 0.4 */
    g_assert_cmpint(abs(pixel[1] - 77), <=, 1);   /* G = 0.3 */
    g_assert_cmpint(abs(pixel[2] - 51), <=, 1);   /* R = 0.2 */
    g_assert_cmpint(abs(pixel[3] - 26), <=, 1);   /* A = 0.1 */

    qtest_quit(qts);
}

static void rv350_test_vertex_program(bool direct)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1820000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t pos_off = 0x1500000;
    const uint32_t col_off = 0x1501000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t pos_base = 0xe0000000u + pos_off;
    const uint32_t col_base = 0xe0000000u + col_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t pos[12];
    uint32_t col[3] = { 0xffff0000, 0xffff0000, 0xffff0000 };
    uint32_t vs[8];
    uint32_t constant[4];
    uint32_t load[4];
    uint32_t draw;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    pos[0] = rv350_float_bits(10.0f);
    pos[1] = rv350_float_bits(10.0f);
    pos[2] = 0;
    pos[3] = rv350_float_bits(1.0f);
    pos[4] = rv350_float_bits(50.0f);
    pos[5] = rv350_float_bits(10.0f);
    pos[6] = 0;
    pos[7] = rv350_float_bits(1.0f);
    pos[8] = rv350_float_bits(10.0f);
    pos[9] = rv350_float_bits(50.0f);
    pos[10] = 0;
    pos[11] = rv350_float_bits(1.0f);
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + pos_off, pos, sizeof(pos));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + col_off, col, sizeof(col));

    vs[0] = rv350_test_pvs_dst(2, 0, 0xf, 2);       /* out0 = in0 * c0 */
    vs[1] = rv350_test_pvs_src(0, 0, 1, 2, 3, 1);
    vs[2] = rv350_test_pvs_src(0, 0, 1, 2, 3, 2);
    vs[3] = rv350_test_pvs_src(0, 4, 4, 4, 4, 1);
    vs[4] = rv350_test_pvs_dst(3, 1, 0xf, 2);       /* out1 = in1 */
    vs[5] = rv350_test_pvs_src(1, 0, 1, 2, 3, 1);
    vs[6] = rv350_test_pvs_src(1, 4, 4, 4, 4, 1);
    vs[7] = rv350_test_pvs_src(1, 4, 4, 4, 4, 1);
    constant[0] = rv350_float_bits(1.0f);
    constant[1] = rv350_float_bits(1.0f);
    constant[2] = rv350_float_bits(1.0f);
    constant[3] = rv350_float_bits(1.0f);

    rv350_cp_append0(ring, &n, RV350_REG_VAP_CNTL_STATUS, 0);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_OUTPUT_VTX_FMT_0, 3);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_PROG_STREAM_CNTL_0,
                     0x21050003u);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTX_SIZE, 5);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLOROFFSET0, rt_base);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLORPITCH0,
                     (6u << 21) | 64);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_PVS_CNTL_1, 1u << 20);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_PVS_CNTL_2, 0);
    if (direct) {
        uint32_t interleaved[15];

        rv350_cp_append0(ring, &n, RV350_REG_VAP_PVS_UPLOAD_ADDR, 0);
        for (x = 0; x < 8; x++) {
            rv350_cp_append0(ring, &n, 0x2204, vs[x]);
        }
        rv350_cp_append0(ring, &n, RV350_REG_VAP_PVS_UPLOAD_ADDR, 512);
        for (x = 0; x < 4; x++) {
            rv350_cp_append0(ring, &n, 0x2204, constant[x]);
        }
        for (x = 0; x < 3; x++) {
            memcpy(&interleaved[x * 5], &pos[x * 4], 16);
            interleaved[x * 5 + 4] = col[x];
        }
        rv350_memwrite(qts, RV350_TEST_VRAM_BASE + pos_off,
                       interleaved, sizeof(interleaved));
        rv350_cp_append0(ring, &n, 0x20c0, 0xffff0001);
        rv350_cp_append0(ring, &n, 0x20c4, 0x0505);
        rv350_cp_append0(ring, &n, 0x20c8, pos_base);
        rv350_cp_append0(ring, &n, 0x20c0, 0xffff0021);
    } else {
        rv350_test_pvs_upload(ring, &n, 0, vs, 8);
        rv350_test_pvs_upload(ring, &n, 512, constant, 4);
        load[0] = 2;
        load[1] = 0x01010404u;
        load[2] = pos_base;
        load[3] = col_base;
        rv350_cp_append3(ring, &n, 0x2f, load, 4);
    }
    draw = (3u << 16) | (2u << 4) | 4u;
    rv350_cp_append3(ring, &n, 0x34, &draw, 1);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xffff0000);

    qtest_quit(qts);
}

static void test_3d_vertex_program(void)
{
    rv350_test_vertex_program(false);
}

static void test_3d_vertex_program_interleaved(void)
{
    rv350_test_vertex_program(true);
}

static void test_3d_triangle_strip(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1830000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[17];
    uint32_t red = 0xffff0000;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    payload[0] = (4u << 16) | (3u << 4) | 6u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = 0;
    payload[4] = red;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = 0;
    payload[8] = red;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = 0;
    payload[12] = red;
    payload[13] = rv350_float_bits(50.0f);
    payload[14] = rv350_float_bits(50.0f);
    payload[15] = 0;
    payload[16] = red;
    rv350_cp_append3(ring, &n, 0x35, payload, 17);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, red);
    g_assert_cmphex(out[5 * 64 + 5], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_3d_flat_shading(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x18d0000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[13];
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_RE_SHADE_MODEL, 0x39595);
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = 0;
    payload[4] = 0xffff0000u;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = 0;
    payload[8] = 0xff00ff00u;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = 0;
    payload[12] = 0xff0000ffu;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xff0000ff);

    qtest_quit(qts);
}

static void test_3d_rs_route(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1940000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[13];
    RV350TestAlu mov = rv350_test_alu_mov_out(2);
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_RS_COUNT, 0);
    rv350_cp_append0(ring, &n, RV350_REG_RS_INST_COUNT, 0);
    rv350_cp_append0(ring, &n, RV350_REG_RS_IP_0, 0);
    rv350_cp_append0(ring, &n, RV350_REG_RS_INST_0,
                     (1u << 14) | (2u << 17));
    rv350_test_load_fs(ring, &n, &mov, 1, NULL, 0);
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = 0;
    payload[4] = 0xffff0000u;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = 0;
    payload[8] = 0xffff0000u;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = 0;
    payload[12] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xffff0000);

    qtest_quit(qts);
}

static void test_3d_cull(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x18e0000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[13];
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_SU_CULL_MODE, 0x5);
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = 0;
    payload[4] = 0xffff0000u;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = 0;
    payload[8] = 0xffff0000u;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = 0;
    payload[12] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xdeadbeef);

    n = 0;
    rv350_cp_append0(ring, &n, RV350_REG_SU_CULL_MODE, 0x6);
    rv350_cp_append3(ring, &n, 0x35, payload, 13);
    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xffff0000);

    qtest_quit(qts);
}

static void test_3d_clip_near(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x18f0000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[16];
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_append0(ring, &n, RV350_REG_VAP_CNTL_STATUS, 1u << 8);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_OUTPUT_VTX_FMT_0, 3);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_PROG_STREAM_CNTL_0,
                     0x22050003u);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x3f);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTX_SIZE, 5);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLOROFFSET0, rt_base);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLORPITCH0,
                     (6u << 21) | 64);
    rv350_cp_append0(ring, &n, RV350_REG_SE_VPORT_XSCALE,
                     rv350_float_bits(32.0f));
    rv350_cp_append0(ring, &n, RV350_REG_SE_VPORT_XOFFSET,
                     rv350_float_bits(32.0f));
    rv350_cp_append0(ring, &n, RV350_REG_SE_VPORT_YSCALE,
                     rv350_float_bits(32.0f));
    rv350_cp_append0(ring, &n, RV350_REG_SE_VPORT_YOFFSET,
                     rv350_float_bits(32.0f));
    rv350_cp_append0(ring, &n, RV350_REG_SE_VPORT_ZSCALE,
                     rv350_float_bits(0.5f));
    rv350_cp_append0(ring, &n, RV350_REG_SE_VPORT_ZOFFSET,
                     rv350_float_bits(0.5f));
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(-1.0f);
    payload[2] = rv350_float_bits(-1.0f);
    payload[3] = 0;
    payload[4] = rv350_float_bits(1.0f);
    payload[5] = 0xffff0000u;
    payload[6] = rv350_float_bits(1.0f);
    payload[7] = rv350_float_bits(-1.0f);
    payload[8] = 0;
    payload[9] = rv350_float_bits(1.0f);
    payload[10] = 0xffff0000u;
    payload[11] = 0;
    payload[12] = rv350_float_bits(1.0f);
    payload[13] = rv350_float_bits(-2.0f);
    payload[14] = rv350_float_bits(1.0f);
    payload[15] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 16);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[10 * 64 + 32], ==, 0xffff0000);
    g_assert_cmphex(out[50 * 64 + 32], ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_3d_us_multinode(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1900000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[13];
    RV350TestAlu alu[2];
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_US_CONFIG, 1);
    rv350_cp_append0(ring, &n, RV350_REG_US_PIXSIZE, 4);
    rv350_cp_append0(ring, &n, RV350_REG_US_CODE_OFFSET, 0);
    rv350_cp_append0(ring, &n, RV350_REG_US_CODE_ADDR_0, 0);
    rv350_cp_append0(ring, &n, RV350_REG_US_CODE_ADDR_0 + 4, 0);
    rv350_cp_append0(ring, &n, RV350_REG_US_CODE_ADDR_0 + 8, 0);
    rv350_cp_append0(ring, &n, RV350_REG_US_CODE_ADDR_0 + 12, 0x40);
    alu[0] = rv350_test_alu_mov_temp(RV350_TEST_SRC_CONST(0), 2);
    alu[1] = rv350_test_alu_mov_out(2);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_RGB_INST_0, alu[0].rgb_inst);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_RGB_ADDR_0, alu[0].rgb_addr);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_ALPHA_INST_0,
                     alu[0].alpha_inst);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_ALPHA_ADDR_0,
                     alu[0].alpha_addr);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_RGB_INST_0 + 4,
                     alu[1].rgb_inst);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_RGB_ADDR_0 + 4,
                     alu[1].rgb_addr);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_ALPHA_INST_0 + 4,
                     alu[1].alpha_inst);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_ALPHA_ADDR_0 + 4,
                     alu[1].alpha_addr);
    rv350_cp_append0(ring, &n, RV350_REG_US_TEX_INST_0, 0);
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0,
                     rv350_test_pack_float24(0.0f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 4,
                     rv350_test_pack_float24(1.0f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 8,
                     rv350_test_pack_float24(0.0f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 12,
                     rv350_test_pack_float24(1.0f));
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = 0;
    payload[4] = 0xffff0000u;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = 0;
    payload[8] = 0xffff0000u;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = 0;
    payload[12] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xff00ff00);

    qtest_quit(qts);
}

static void test_3d_texture_mipmap(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1910000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t pos_off = 0x1500000;
    const uint32_t tex_off = 0x1501000;
    const uint32_t texdata_off = 0x1502000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t pos_base = 0xe0000000u + pos_off;
    const uint32_t tex_base = 0xe0000000u + tex_off;
    const uint32_t texdata_base = 0xe0000000u + texdata_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t pos[12];
    uint32_t tex[8];
    uint32_t texels[32] = { 0 };
    uint32_t load[4];
    uint32_t texinst;
    uint32_t draw;
    RV350TestAlu mov = rv350_test_alu_mov_out(2);
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    pos[0] = 0;
    pos[1] = 0;
    pos[2] = 0;
    pos[3] = rv350_float_bits(64.0f);
    pos[4] = 0;
    pos[5] = 0;
    pos[6] = rv350_float_bits(64.0f);
    pos[7] = rv350_float_bits(64.0f);
    pos[8] = 0;
    pos[9] = 0;
    pos[10] = rv350_float_bits(64.0f);
    pos[11] = 0;
    tex[0] = 0;
    tex[1] = 0;
    tex[2] = rv350_float_bits(1.0f);
    tex[3] = 0;
    tex[4] = rv350_float_bits(1.0f);
    tex[5] = rv350_float_bits(1.0f);
    tex[6] = 0;
    tex[7] = rv350_float_bits(1.0f);
    for (x = 0; x < 16; x++) {
        texels[x] = 0xff112233u;
    }
    texels[16] = 0xffff0000u;
    texels[17] = 0xff00ff00u;
    texels[24] = 0xff0000ffu;
    texels[25] = 0xffffffffu;
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + pos_off, pos, sizeof(pos));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + tex_off, tex, sizeof(tex));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + texdata_off, texels,
                   sizeof(texels));

    rv350_cp_append0(ring, &n, RV350_REG_VAP_CNTL_STATUS, 1u << 8);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_OUTPUT_VTX_FMT_0, 1);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_OUTPUT_VTX_FMT_1, 4);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_PROG_STREAM_CNTL_0,
                     0x26010002u);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTX_SIZE, 8);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLOROFFSET0, rt_base);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLORPITCH0,
                     (6u << 21) | 64);
    rv350_cp_append0(ring, &n, RV350_REG_TX_ENABLE, 1);
    rv350_cp_append0(ring, &n, RV350_REG_TX_FILTER0_0, 0x2a12u);
    rv350_cp_append0(ring, &n, RV350_REG_TX_FILTER1_0, 0);
    rv350_cp_append0(ring, &n, RV350_REG_TX_SIZE_0,
                     3u | (3u << 11) | (1u << 26) | (1u << 31));
    rv350_cp_append0(ring, &n, RV350_REG_TX_FORMAT_0, 0xa60cu);
    rv350_cp_append0(ring, &n, RV350_REG_TX_PITCH_0, 3);
    rv350_cp_append0(ring, &n, RV350_REG_TX_OFFSET_0, texdata_base);
    load[0] = 2;
    load[1] = 0x02020303u;
    load[2] = pos_base;
    load[3] = tex_base;
    rv350_cp_append3(ring, &n, 0x2f, load, 4);
    texinst = 1u | (2u << 6) | (4u << 15);
    rv350_test_load_fs(ring, &n, &mov, 1, &texinst, 1);
    draw = (4u << 16) | (2u << 4) | 13u;
    rv350_cp_append3(ring, &n, 0x34, &draw, 1);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[8 * 64 + 8], ==, 0xffff0000);
    g_assert_cmphex(out[8 * 64 + 40], ==, 0xff00ff00);
    g_assert_cmphex(out[40 * 64 + 8], ==, 0xff0000ff);
    g_assert_cmphex(out[40 * 64 + 40], ==, 0xffffffff);

    qtest_quit(qts);
}

static void test_3d_indexed_draw(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1840000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t pos_off = 0x1500000;
    const uint32_t col_off = 0x1501000;
    const uint32_t idx_off = 0x1502000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t pos_base = 0xe0000000u + pos_off;
    const uint32_t col_base = 0xe0000000u + col_off;
    const uint32_t idx_base = 0xe0000000u + idx_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t pos[12];
    uint32_t col[4] = { 0xffff0000, 0xffff0000, 0xffff0000, 0xffff0000 };
    uint32_t idx[3] = { 0x00010000u, 0x00000002u, 0x00030002u };
    uint32_t load[4];
    uint32_t ib[3];
    uint32_t draw;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));
    pos[0] = rv350_float_bits(0.0f);
    pos[1] = rv350_float_bits(0.0f);
    pos[2] = 0;
    pos[3] = rv350_float_bits(64.0f);
    pos[4] = rv350_float_bits(0.0f);
    pos[5] = 0;
    pos[6] = rv350_float_bits(64.0f);
    pos[7] = rv350_float_bits(64.0f);
    pos[8] = 0;
    pos[9] = rv350_float_bits(0.0f);
    pos[10] = rv350_float_bits(64.0f);
    pos[11] = 0;
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + pos_off, pos, sizeof(pos));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + col_off, col, sizeof(col));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + idx_off, idx, sizeof(idx));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VF_MAX_VTX_INDX, 3);
    load[0] = 2;
    load[1] = 0x01010303u;
    load[2] = pos_base;
    load[3] = col_base;
    rv350_cp_append3(ring, &n, 0x2f, load, 4);
    draw = (6u << 16) | (1u << 4) | 4u;
    rv350_cp_append3(ring, &n, 0x36, &draw, 1);
    ib[0] = 0;
    ib[1] = idx_base;
    ib[2] = 3;
    rv350_cp_append3(ring, &n, 0x33, ib, 3);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[32 * 64 + 32], ==, 0xffff0000);
    g_assert_cmphex(out[5 * 64 + 5], ==, 0xffff0000);

    /* Catalyst emits DRAW_128 with six packed 16-bit inline indices. */
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));
    n = 0;
    ib[0] = draw;
    ib[1] = 0x00010000u;
    ib[2] = 0x00000002u;
    {
        uint32_t inline_draw[] = { ib[0], ib[1], ib[2], 0x00030002u };

        rv350_cp_append3(ring, &n, 0x39, inline_draw,
                         ARRAY_SIZE(inline_draw));
    }
    rv350_test_run_ring(qts, ring, n, ring_off + 0x1000, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[16 * 64 + 48], ==, 0xffff0000);
    g_assert_cmphex(out[48 * 64 + 16], ==, 0xffff0000);

    qtest_quit(qts);
}

static void rv350_test_texture_rgba8(bool tiled, unsigned point_precision)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1850000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t pos_off = 0x1500000;
    const uint32_t tex_off = 0x1501000;
    const uint32_t texdata_off = 0x1502000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t pos_base = 0xe0000000u + pos_off;
    const uint32_t tex_base = 0xe0000000u + tex_off;
    const uint32_t texdata_base = 0xe0000000u + texdata_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t pos[12];
    uint32_t tex[8];
    uint32_t texels[512] = { 0 };
    uint32_t load[4];
    uint32_t texinst;
    uint32_t draw;
    RV350TestAlu mov = rv350_test_alu_mov_out(2);
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    pos[0] = 0;
    pos[1] = 0;
    pos[2] = 0;
    pos[3] = rv350_float_bits(64.0f);
    pos[4] = 0;
    pos[5] = 0;
    pos[6] = rv350_float_bits(64.0f);
    pos[7] = rv350_float_bits(64.0f);
    pos[8] = 0;
    pos[9] = 0;
    pos[10] = rv350_float_bits(64.0f);
    pos[11] = 0;
    tex[0] = 0;
    tex[1] = 0;
    tex[2] = rv350_float_bits(1.0f);
    tex[3] = 0;
    tex[4] = rv350_float_bits(1.0f);
    tex[5] = rv350_float_bits(1.0f);
    tex[6] = 0;
    tex[7] = rv350_float_bits(1.0f);
    for (x = 0; x < 16; x++) {
        unsigned at = tiled ? (x / 8) * 64 + (x % 8) : x;

        texels[at] = (((x & 3) + (x >> 2)) & 1) ?
                     0xff00ff00u : 0xffff0000u;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + pos_off, pos, sizeof(pos));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + tex_off, tex, sizeof(tex));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + texdata_off, texels,
                   sizeof(texels));

    rv350_cp_append0(ring, &n, RV350_REG_VAP_CNTL_STATUS, 1u << 8);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_OUTPUT_VTX_FMT_0, 1);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_OUTPUT_VTX_FMT_1, 4);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_PROG_STREAM_CNTL_0,
                     0x26010002u);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTX_SIZE, 8);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLOROFFSET0, rt_base);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLORPITCH0,
                     (6u << 21) | 64 | (tiled ? 3u << 16 : 0));
    rv350_cp_append0(ring, &n, RV350_REG_TX_ENABLE, 1);
    rv350_cp_append0(ring, &n, RV350_REG_TX_FILTER0_0, 0x0a12u);
    rv350_cp_append0(ring, &n, RV350_REG_TX_FILTER1_0, 0);
    rv350_cp_append0(ring, &n, RV350_REG_TX_SIZE_0,
                     3u | (3u << 11) | (1u << 31));
    rv350_cp_append0(ring, &n, RV350_REG_TX_FORMAT_0, 0xa60cu);
    rv350_cp_append0(ring, &n, RV350_REG_TX_PITCH_0, tiled ? 31 : 3);
    rv350_cp_append0(ring, &n, RV350_REG_TX_OFFSET_0,
                     texdata_base | (tiled ? 12 : 0));
    load[0] = 2;
    load[1] = 0x02020303u;
    load[2] = pos_base;
    load[3] = tex_base;
    rv350_cp_append3(ring, &n, 0x2f, load, 4);
    texinst = 1u | (2u << 6) | (1u << 15);
    rv350_test_load_fs(ring, &n, &mov, 1, &texinst, 1);
    draw = (4u << 16) | (2u << 4) | 13u;
    if (point_precision) {
        pos[0] = pos[1] = rv350_float_bits(32.0f);
        rv350_memwrite(qts, RV350_TEST_VRAM_BASE + pos_off, pos, sizeof(pos));
        /* Stuffed coordinates are generated after the VAP output stage. */
        rv350_cp_append0(ring, &n, RV350_REG_VAP_OUTPUT_VTX_FMT_1, 0);
        rv350_cp_append0(ring, &n, RV350_REG_RS_INST_COUNT, 0);
        rv350_cp_append0(ring, &n, RV350_REG_RS_IP_0,
                         (1u << 16) | (4u << 19) | (5u << 22));
        rv350_cp_append0(ring, &n, RV350_REG_RS_INST_0, (1u << 6) | 8u);
        rv350_cp_append0(ring, &n, 0x4008, (1u << 16) | 1u);
        rv350_cp_append0(ring, &n, 0x4018,
                         point_precision == 16 ? 1u << 16 : 0);
        rv350_cp_append0(ring, &n, 0x4200, 0);
        rv350_cp_append0(ring, &n, 0x4204, rv350_float_bits(1.0f));
        rv350_cp_append0(ring, &n, 0x4208, rv350_float_bits(1.0f));
        rv350_cp_append0(ring, &n, 0x420c, 0);
        rv350_cp_append0(ring, &n, 0x421c,
                         (32 * point_precision << 16) | (32 * point_precision));
        draw = (1u << 16) | (2u << 4) | 1u;
    }
    rv350_cp_append3(ring, &n, 0x34, &draw, 1);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    /* Physical offsets cross both microtile and macrotile boundaries. */
    g_assert_cmphex(out[tiled ? 272 : 8 * 64 + 8], ==, 0xffff0000);
    g_assert_cmphex(out[tiled ? 304 : 8 * 64 + 24], ==, 0xff00ff00);
    g_assert_cmphex(out[tiled ? 1328 : 24 * 64 + 24], ==, 0xffff0000);
    g_assert_cmphex(out[tiled ? 2864 : 40 * 64 + 56], ==, 0xff00ff00);

    /* Node instruction addresses are relative to US_CODE_OFFSET. */
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));
    n = 0;
    rv350_cp_append0(ring, &n, RV350_REG_US_CODE_OFFSET, 26u | (26u << 13));
    rv350_cp_append0(ring, &n, RV350_REG_US_TEX_INST_0, 0);
    rv350_cp_append0(ring, &n, RV350_REG_US_TEX_INST_0 + 26 * 4, texinst);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_RGB_INST_0 + 26 * 4,
                     mov.rgb_inst);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_RGB_ADDR_0 + 26 * 4,
                     mov.rgb_addr);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_ALPHA_INST_0 + 26 * 4,
                     mov.alpha_inst);
    rv350_cp_append0(ring, &n, RV350_REG_US_ALU_ALPHA_ADDR_0 + 26 * 4,
                     mov.alpha_addr);
    rv350_cp_append3(ring, &n, 0x34, &draw, 1);
    rv350_test_run_ring(qts, ring, n, ring_off + 0x1000, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[tiled ? 272 : 8 * 64 + 8], ==, 0xffff0000);
    g_assert_cmphex(out[tiled ? 304 : 8 * 64 + 24], ==, 0xff00ff00);

    /* Shader sampler IDs are assigned by TX_FILTER0, not descriptor index. */
    for (unsigned mapping = 0; mapping < 2; mapping++) {
        unsigned descriptor = mapping ? 1 : 9;
        unsigned sampler = mapping ? 7 : 0;
        unsigned delta = descriptor * 4;

        rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                       sizeof(sentinel));
        n = 0;
        /* An enabled earlier descriptor must not steal this shader's load. */
        rv350_cp_append0(ring, &n, RV350_REG_TX_FILTER0_0,
                         (3u << 28) | 0x0a12u);
        rv350_cp_append0(ring, &n, RV350_REG_TX_OFFSET_0,
                         texdata_base + sizeof(texels));
        rv350_cp_append0(ring, &n, RV350_REG_TX_ENABLE,
                         1u | (1u << descriptor));
        rv350_cp_append0(ring, &n, RV350_REG_TX_FILTER0_0 + delta,
                         (sampler << 28) | 0x0a12u);
        rv350_cp_append0(ring, &n, RV350_REG_TX_FILTER1_0 + delta, 0);
        rv350_cp_append0(ring, &n, RV350_REG_TX_SIZE_0 + delta,
                         3u | (3u << 11) | (1u << 31));
        rv350_cp_append0(ring, &n, RV350_REG_TX_FORMAT_0 + delta, 0xa60cu);
        rv350_cp_append0(ring, &n, RV350_REG_TX_PITCH_0 + delta,
                         tiled ? 31 : 3);
        rv350_cp_append0(ring, &n, RV350_REG_TX_OFFSET_0 + delta,
                         texdata_base | (tiled ? 12 : 0));
        rv350_cp_append0(ring, &n, RV350_REG_US_TEX_INST_0 + 26 * 4,
                         texinst | (sampler << 11));
        rv350_cp_append3(ring, &n, 0x34, &draw, 1);
        rv350_test_run_ring(qts, ring, n, ring_off + 0x2000, 8);
        qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
        g_assert_cmphex(out[tiled ? 272 : 8 * 64 + 8], ==, 0xffff0000);
        g_assert_cmphex(out[tiled ? 304 : 8 * 64 + 24], ==, 0xff00ff00);
    }

    /* Upload a 16-bit square-tiled image through the CPU surface aperture. */
    if (!point_precision) {
        const uint64_t mmio = RV350_TEST_MMIO_BASE;

        qtest_writel(qts, mmio + 0x0b04, texdata_off);
        qtest_writel(qts, mmio + 0x0b08, texdata_off + 128 * 64 - 1);
        qtest_writel(qts, mmio + 0x0b0c, 0x70000 | 128 / 8);
        for (unsigned y = 0; y < 64; y++) {
            for (x = 0; x < 64; x++) {
                qtest_writew(qts, RV350_TEST_VRAM_BASE + texdata_off +
                             y * 128 + x * 2,
                             ((x / 16 + y / 16) & 1) ? 0x83e0 : 0xfc00);
            }
        }
        qtest_writel(qts, mmio + 0x0b00, 1u << 8);
        /* Check physical bytes independently of the texture sampler. */
        g_assert_cmphex(qtest_readw(qts, RV350_TEST_VRAM_BASE +
                                   texdata_off + 3648), ==, 0x83e0);
        n = 0;
        rv350_cp_append0(ring, &n, RV350_REG_TX_ENABLE, 1);
        rv350_cp_append0(ring, &n, RV350_REG_TX_FILTER0_0, 0x0a12u);
        rv350_cp_append0(ring, &n, RV350_REG_TX_SIZE_0,
                         63u | (63u << 11) | (1u << 31));
        rv350_cp_append0(ring, &n, RV350_REG_TX_FORMAT_0, 0xa60bu);
        rv350_cp_append0(ring, &n, RV350_REG_TX_PITCH_0, 63);
        rv350_cp_append0(ring, &n, RV350_REG_TX_OFFSET_0, texdata_base | 0x14);
        rv350_cp_append0(ring, &n, RV350_REG_US_TEX_INST_0 + 26 * 4, texinst);
        rv350_cp_append3(ring, &n, 0x34, &draw, 1);
        rv350_test_run_ring(qts, ring, n, ring_off + 0x3000, 8);
        qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
        g_assert_cmphex(out[tiled ? 272 : 8 * 64 + 8], ==, 0xffff0000);
        g_assert_cmphex(out[tiled ? 304 : 8 * 64 + 24], ==, 0xff00ff00);

        /* D3D8/9 upload RGB565 via a repeated-write host data port. */
        uint32_t *upload = g_new(uint32_t, 2049);

        upload[0] = (2047u << 16) | 0x8000 | (0x17e4 / 4);
        for (unsigned y = 0; y < 64; y++) {
            for (x = 0; x < 64; x += 2) {
                uint32_t pixel = ((x / 16 + y / 16) & 1) ? 0xf800 : 0x07e0;

                upload[1 + y * 32 + x / 2] = pixel | (pixel << 16);
            }
        }
        qtest_writel(qts, mmio + 0x146c, 0x53cc34fa);
        qtest_writel(qts, mmio + 0x1404, texdata_base);
        qtest_writel(qts, mmio + 0x1408, 128);
        qtest_writel(qts, mmio + 0x1700, 7);
        qtest_writel(qts, mmio + 0x16ec, 0);
        qtest_writel(qts, mmio + 0x16f0, 0x00400040);
        qtest_writel(qts, mmio + 0x1438, 0);
        qtest_writel(qts, mmio + 0x143c, 0x00400040);
        rv350_test_run_ring(qts, upload, 2049, ring_off + 0x4000, 11);
        g_free(upload);
        g_assert_cmphex(qtest_readw(qts, RV350_TEST_VRAM_BASE +
                                   texdata_off + 3648), ==, 0xf800);
        /* A complete upload must ignore later unsolicited port writes. */
        qtest_writel(qts, mmio + 0x17e4, 0);
        g_assert_cmphex(qtest_readw(qts, RV350_TEST_VRAM_BASE +
                                   texdata_off), ==, 0x07e0);
        n = 0;
        rv350_cp_append0(ring, &n, RV350_REG_TX_FORMAT_0, 0xa606u);
        rv350_cp_append3(ring, &n, 0x34, &draw, 1);
        rv350_test_run_ring(qts, ring, n, ring_off + 0x7000, 8);
        qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
        g_assert_cmphex(out[tiled ? 272 : 8 * 64 + 8], ==, 0xff00ff00);
        g_assert_cmphex(out[tiled ? 304 : 8 * 64 + 24], ==, 0xffff0000);

        /* Odd row widths consume padding; clipped pixels still consume data. */
        rv350_memwrite(qts, RV350_TEST_VRAM_BASE + texdata_off + 0x4000,
                       sentinel, 16);
        qtest_writel(qts, mmio + 0x1404, texdata_base + 0x4000);
        qtest_writel(qts, mmio + 0x1408, 8);
        qtest_writel(qts, mmio + 0x1700, 0);
        qtest_writel(qts, mmio + 0x16f0, 0x00020003);
        qtest_writel(qts, mmio + 0x1438, 1);
        qtest_writel(qts, mmio + 0x143c, 0x00020003);
        qtest_writel(qts, mmio + 0x17e4, 0xaaaa1111);
        qtest_writel(qts, mmio + 0x17e4, 0xbbbb2222);
        qtest_writel(qts, mmio + 0x17e4, 0xcccc3333);
        qtest_writel(qts, mmio + 0x17e4, 0xdddd4444);
        g_assert_cmphex(qtest_readl(qts, RV350_TEST_VRAM_BASE +
                                   texdata_off + 0x4000), ==, 0x1111beef);
        g_assert_cmphex(qtest_readl(qts, RV350_TEST_VRAM_BASE +
                                   texdata_off + 0x4004), ==, 0xdeadaaaa);
        g_assert_cmphex(qtest_readl(qts, RV350_TEST_VRAM_BASE +
                                   texdata_off + 0x4008), ==, 0x3333beef);
        g_assert_cmphex(qtest_readl(qts, RV350_TEST_VRAM_BASE +
                                   texdata_off + 0x400c), ==, 0xdeadcccc);
    }

    if (point_precision) {
        const uint32_t clear_off = 0x1600000;
        uint32_t guard = 0xdeadbeef;

        /* Catalyst clears another color region through the depth unit. */
        rv350_memwrite(qts, RV350_TEST_VRAM_BASE + clear_off - 4,
                       &guard, sizeof(guard));
        rv350_memwrite(qts, RV350_TEST_VRAM_BASE + clear_off, sentinel,
                       sizeof(sentinel));
        rv350_memwrite(qts, RV350_TEST_VRAM_BASE + clear_off + sizeof(out),
                       &guard, sizeof(guard));
        n = 0;
        rv350_cp_append0(ring, &n, RV350_REG_ZB_CNTL, 5);
        rv350_cp_append0(ring, &n, RV350_REG_ZB_FORMAT, 2);
        rv350_cp_append0(ring, &n, RV350_REG_ZB_DEPTHOFFSET,
                         0xe0000000u + clear_off);
        rv350_cp_append0(ring, &n, RV350_REG_ZB_DEPTHPITCH,
                         64 | (tiled ? 3u << 16 : 0));
        rv350_cp_append0(ring, &n, 0x4f1c, 1u << 5);
        rv350_cp_append0(ring, &n, 0x4f28, 0xff183456);
        rv350_cp_append3(ring, &n, 0x34, &draw, 1);
        rv350_test_run_ring(qts, ring, n, ring_off, 8);
        qtest_memread(qts, RV350_TEST_VRAM_BASE + clear_off, out, sizeof(out));
        for (x = 0; x < 64 * 64; x++) {
            g_assert_cmphex(out[x], ==, 0xff183456);
        }
        g_assert_cmphex(qtest_readl(qts, RV350_TEST_VRAM_BASE + clear_off - 4),
                        ==, guard);
        g_assert_cmphex(qtest_readl(qts, RV350_TEST_VRAM_BASE + clear_off +
                                    sizeof(out)), ==, guard);
    }

    qtest_quit(qts);
}

static void test_3d_texture_rgba8(void)
{
    rv350_test_texture_rgba8(false, 0);
}

static void test_3d_texture_tiled(void)
{
    rv350_test_texture_rgba8(true, 0);
}

static void test_3d_point_texture(void)
{
    rv350_test_texture_rgba8(false, 12);
    rv350_test_texture_rgba8(true, 16);
}

static void test_3d_fragment_mov(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1860000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[13];
    RV350TestAlu mov = rv350_test_alu_mov_out(0);
    uint32_t red = 0xffff0000;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_test_load_fs(ring, &n, &mov, 1, NULL, 0);
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = 0;
    payload[4] = red;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = 0;
    payload[8] = red;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = 0;
    payload[12] = red;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    g_assert_cmphex(out[20 * 64 + 20], ==, red);

    qtest_quit(qts);
}

static void test_3d_fragment_mad(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1870000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[17];
    RV350TestAlu mad = rv350_test_alu_mad_const();
    uint8_t *pixel;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_append0(ring, &n, RV350_REG_VAP_CNTL_STATUS, 1u << 8);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_OUTPUT_VTX_FMT_0, 1);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_PROG_STREAM_CNTL_0, 0x2002);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTX_SIZE, 4);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLOROFFSET0, rt_base);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLORPITCH0,
                     (6u << 21) | 64);
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 0,
                     rv350_test_pack_float24(0.25f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 4,
                     rv350_test_pack_float24(0.5f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 8,
                     rv350_test_pack_float24(0.75f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 12,
                     rv350_test_pack_float24(0.5f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 16,
                     rv350_test_pack_float24(2.0f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 20,
                     rv350_test_pack_float24(1.0f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 24,
                     rv350_test_pack_float24(0.5f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 28,
                     rv350_test_pack_float24(0.5f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 32,
                     rv350_test_pack_float24(0.1f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 36,
                     rv350_test_pack_float24(0.21f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 40,
                     rv350_test_pack_float24(0.3f));
    rv350_cp_append0(ring, &n, RV350_REG_PFS_PARAM_0 + 44,
                     rv350_test_pack_float24(0.25f));
    rv350_test_load_fs(ring, &n, &mad, 1, NULL, 0);
    payload[0] = (4u << 16) | (3u << 4) | 13u;
    payload[1] = 0;
    payload[2] = 0;
    payload[3] = 0;
    payload[4] = 0;
    payload[5] = rv350_float_bits(64.0f);
    payload[6] = 0;
    payload[7] = 0;
    payload[8] = 0;
    payload[9] = rv350_float_bits(64.0f);
    payload[10] = rv350_float_bits(64.0f);
    payload[11] = 0;
    payload[12] = 0;
    payload[13] = 0;
    payload[14] = rv350_float_bits(64.0f);
    payload[15] = 0;
    payload[16] = 0;
    rv350_cp_append3(ring, &n, 0x35, payload, 17);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    pixel = (uint8_t *)&out[10 * 64 + 10];
    g_assert_cmpint(abs(pixel[0] - 172), <=, 1);  /* B = 0.675 */
    g_assert_cmpint(abs(pixel[1] - 181), <=, 1);  /* G = 0.71 */
    g_assert_cmpint(abs(pixel[2] - 153), <=, 1);  /* R = 0.6 */
    g_assert_cmpint(abs(pixel[3] - 128), <=, 1);  /* A = 0.5 */

    qtest_quit(qts);
}

static void test_3d_depth_test(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1880000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t depth_off = 0x1600000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t depth_base = 0xe0000000u + depth_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint16_t depth[64 * 64];
    uint16_t z;
    uint32_t payload[13];
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
        depth[x] = 0xffff;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + depth_off, depth,
                   sizeof(depth));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_DEPTHOFFSET, depth_base);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_DEPTHPITCH, 64);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_FORMAT, 0);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_CNTL, (1u << 1) | (1u << 2));
    rv350_cp_append0(ring, &n, RV350_REG_ZB_ZSTENCILCNTL, 1);
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = rv350_float_bits(0.5f);
    payload[4] = 0xffff0000u;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = rv350_float_bits(0.5f);
    payload[8] = 0xffff0000u;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = rv350_float_bits(0.5f);
    payload[12] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);
    payload[3] = rv350_float_bits(0.7f);
    payload[4] = 0xff00ff00u;
    payload[7] = rv350_float_bits(0.7f);
    payload[8] = 0xff00ff00u;
    payload[11] = rv350_float_bits(0.7f);
    payload[12] = 0xff00ff00u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    qtest_memread(qts, RV350_TEST_VRAM_BASE + depth_off + (20 * 64 + 20) * 2,
                  &z, sizeof(z));
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xffff0000);
    g_assert_cmpint(abs((int)z - 32768), <=, 1);

    qtest_quit(qts);
}

static void test_3d_alpha_blend(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1890000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t payload[13];
    uint8_t *pixel;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = 0;
    payload[4] = 0xffff0000u;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = 0;
    payload[8] = 0xffff0000u;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = 0;
    payload[12] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_CBLEND,
                     1u | (38u << 16) | (39u << 24));
    payload[4] = 0x800000ffu;
    payload[8] = 0x800000ffu;
    payload[12] = 0x800000ffu;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    pixel = (uint8_t *)&out[20 * 64 + 20];
    g_assert_cmpint(abs(pixel[0] - 128), <=, 1);
    g_assert_cmpint(abs(pixel[2] - 128), <=, 1);

    /* Catalyst's premultiplied icon blend sets READ_ENABLE (bit 2). */
    n = 0;
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_CBLEND, 0);
    payload[4] = payload[8] = payload[12] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_ABLEND,
                     (32u << 16) | (32u << 24));
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_CBLEND, 0x27210005);
    payload[4] = payload[8] = payload[12] = 0x80000080u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);
    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    pixel = (uint8_t *)&out[20 * 64 + 20];
    g_assert_cmpint(pixel[0], ==, 128);
    g_assert_cmpint(abs(pixel[2] - 127), <=, 1);
    g_assert_cmpint(pixel[3], ==, 255);

    /* With bit 1 set, ABLEND changes alpha alone, preserving RGB rules. */
    n = 0;
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_CBLEND, 0);
    payload[4] = payload[8] = payload[12] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_CBLEND, 0x27210007);
    payload[4] = payload[8] = payload[12] = 0x80000080u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);
    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    pixel = (uint8_t *)&out[20 * 64 + 20];
    g_assert_cmpint(pixel[0], ==, 128);
    g_assert_cmpint(abs(pixel[2] - 127), <=, 1);
    g_assert_cmpint(pixel[3], ==, 0);

    qtest_quit(qts);
}

static void test_3d_render_target_formats(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x18a0000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt2_off = 0x1410000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t rt2_base = 0xe0000000u + rt2_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t payload[13];
    uint16_t value;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt2_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLORPITCH0,
                     (4u << 21) | 128);
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = 0;
    payload[4] = 0xffff0000u;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = 0;
    payload[8] = 0xffff0000u;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = 0;
    payload[12] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLOROFFSET0, rt2_base);
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_COLORPITCH0,
                     (3u << 21) | 128);
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off + (20 * 128 + 20) * 2,
                  &value, sizeof(value));
    g_assert_cmphex(value, ==, 0xf800);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt2_off + (20 * 128 + 20) * 2,
                  &value, sizeof(value));
    g_assert_cmphex(value, ==, 0xfc00);

    qtest_quit(qts);
}

static void test_3d_stencil(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x18b0000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t depth_off = 0x1600000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t depth_base = 0xe0000000u + depth_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t packed;
    uint32_t payload[13];
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_DEPTHOFFSET, depth_base);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_DEPTHPITCH, 64);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_FORMAT, 2);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_CNTL, 1);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_STENCILREFMASK, 0x00ffff05u);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_ZSTENCILCNTL,
                     (7u << 3) | (2u << 9));
    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = 0;
    payload[4] = 0xffff0000u;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = 0;
    payload[8] = 0xffff0000u;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = 0;
    payload[12] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);
    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + depth_off + (20 * 64 + 20) * 4,
                  &packed, sizeof(packed));
    g_assert_cmphex(packed & 0xff, ==, 5);

    n = 0;
    rv350_cp_append0(ring, &n, RV350_REG_ZB_STENCILREFMASK, 0x00ffff06u);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_ZSTENCILCNTL,
                     (3u << 3) | (1u << 6));
    payload[4] = 0xff0000ffu;
    payload[8] = 0xff0000ffu;
    payload[12] = 0xff0000ffu;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);
    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    qtest_memread(qts, RV350_TEST_VRAM_BASE + depth_off + (20 * 64 + 20) * 4,
                  &packed, sizeof(packed));
    g_assert_cmphex(out[20 * 64 + 20], ==, 0xffff0000);
    g_assert_cmphex(packed & 0xff, ==, 0);

    qtest_quit(qts);
}

static void test_3d_z_stencil_blend(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x1930000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t depth_off = 0x1600000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    const uint32_t depth_base = 0xe0000000u + depth_off;
    uint32_t ring[256];
    uint32_t sentinel[64 * 64];
    uint32_t out[64 * 64];
    uint32_t depth[64 * 64];
    uint32_t packed;
    uint32_t payload[13];
    uint8_t *pixel;
    int n = 0, x;

    for (x = 0; x < 64 * 64; x++) {
        sentinel[x] = 0xdeadbeef;
        depth[x] = 0xffffff00u;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, sentinel,
                   sizeof(sentinel));
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + depth_off, depth,
                   sizeof(depth));

    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_DEPTHOFFSET, depth_base);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_DEPTHPITCH, 64);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_FORMAT, 2);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_STENCILREFMASK, 0x00ffff05u);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_CNTL, 7);
    rv350_cp_append0(ring, &n, RV350_REG_ZB_ZSTENCILCNTL,
                     1u | (7u << 3) | (2u << 9));

    payload[0] = (3u << 16) | (3u << 4) | 4u;
    payload[1] = rv350_float_bits(10.0f);
    payload[2] = rv350_float_bits(10.0f);
    payload[3] = rv350_float_bits(0.5f);
    payload[4] = 0xffff0000u;
    payload[5] = rv350_float_bits(50.0f);
    payload[6] = rv350_float_bits(10.0f);
    payload[7] = rv350_float_bits(0.5f);
    payload[8] = 0xffff0000u;
    payload[9] = rv350_float_bits(10.0f);
    payload[10] = rv350_float_bits(50.0f);
    payload[11] = rv350_float_bits(0.5f);
    payload[12] = 0xffff0000u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_cp_append0(ring, &n, RV350_REG_ZB_ZSTENCILCNTL,
                     1u | (3u << 3));
    rv350_cp_append0(ring, &n, RV350_REG_RB3D_CBLEND,
                     1u | (38u << 16) | (39u << 24));
    payload[3] = rv350_float_bits(0.3f);
    payload[4] = 0x800000ffu;
    payload[7] = rv350_float_bits(0.3f);
    payload[8] = 0x800000ffu;
    payload[11] = rv350_float_bits(0.3f);
    payload[12] = 0x800000ffu;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    payload[3] = rv350_float_bits(0.7f);
    payload[4] = 0xff00ff00u;
    payload[7] = rv350_float_bits(0.7f);
    payload[8] = 0xff00ff00u;
    payload[11] = rv350_float_bits(0.7f);
    payload[12] = 0xff00ff00u;
    rv350_cp_append3(ring, &n, 0x35, payload, 13);

    rv350_test_run_ring(qts, ring, n, ring_off, 8);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, out, sizeof(out));
    qtest_memread(qts, RV350_TEST_VRAM_BASE + depth_off + (20 * 64 + 20) * 4,
                  &packed, sizeof(packed));
    pixel = (uint8_t *)&out[20 * 64 + 20];
    g_assert_cmpint(abs(pixel[0] - 128), <=, 1);
    g_assert_cmpint(abs(pixel[2] - 128), <=, 1);
    g_assert_cmphex(packed & 0xff, ==, 5);
    g_assert_cmpint(abs((int)(packed >> 8) - 5033165), <=, 1);

    qtest_quit(qts);
}

static void test_3d_invalid_vbpntr(void)
{
    QTestState *qts = rv350_test_start();
    const uint32_t ring_off = 0x18c0000;
    const uint32_t rt_off = 0x1400000;
    const uint32_t rt_base = 0xe0000000u + rt_off;
    uint32_t ring[128];
    uint32_t sentinel = 0xdeadbeef;
    uint32_t value;
    uint32_t bad[2] = { 2, 0x01010303u };
    uint32_t draw;
    int n = 0;

    rv350_memwrite(qts, RV350_TEST_VRAM_BASE + rt_off, &sentinel,
                   sizeof(sentinel));
    rv350_cp_add_3d_state(ring, &n, rt_base, 256);
    rv350_cp_append0(ring, &n, RV350_REG_VAP_VTE_CNTL, 0x300);
    rv350_cp_append3(ring, &n, 0x2f, bad, 2);
    draw = (3u << 16) | (2u << 4) | 4u;
    rv350_cp_append3(ring, &n, 0x34, &draw, 1);

    rv350_test_run_ring(qts, ring, n, ring_off, 6);
    qtest_memread(qts, RV350_TEST_VRAM_BASE + rt_off, &value, sizeof(value));
    g_assert_cmphex(value, ==, 0xdeadbeef);

    qtest_quit(qts);
}

static void test_vga_sequencer_graphics(void)
{
    QTestState *qts = rv350_test_start();

    qtest_outb(qts, 0x3c4, 0x02);
    qtest_outb(qts, 0x3c5, 0x0f);
    g_assert_cmphex(qtest_inb(qts, 0x3c4), ==, 0x02);
    g_assert_cmphex(qtest_inb(qts, 0x3c5), ==, 0x0f);

    qtest_outb(qts, 0x3ce, 0x05);
    qtest_outb(qts, 0x3cf, 0x10);
    g_assert_cmphex(qtest_inb(qts, 0x3ce), ==, 0x05);
    g_assert_cmphex(qtest_inb(qts, 0x3cf), ==, 0x10);

    qtest_quit(qts);
}

static void test_vga_crtc_lock(void)
{
    QTestState *qts = rv350_test_start();

    /* Select color emulation so 0x3d4/0x3d5 are valid. */
    qtest_outb(qts, 0x3c2, 0x23);

    qtest_outb(qts, 0x3d4, 0x00);
    qtest_outb(qts, 0x3d5, 0x5a);
    g_assert_cmphex(qtest_inb(qts, 0x3d5), ==, 0x5a);

    /* CR11 bit 7 locks writes to CR0..CR7. */
    qtest_outb(qts, 0x3d4, 0x11);
    qtest_outb(qts, 0x3d5, 0x80);
    qtest_outb(qts, 0x3d4, 0x00);
    qtest_outb(qts, 0x3d5, 0x33);
    g_assert_cmphex(qtest_inb(qts, 0x3d5), ==, 0x5a);

    qtest_outb(qts, 0x3d4, 0x11);
    qtest_outb(qts, 0x3d5, 0x00);
    qtest_outb(qts, 0x3d4, 0x00);
    qtest_outb(qts, 0x3d5, 0x33);
    g_assert_cmphex(qtest_inb(qts, 0x3d5), ==, 0x33);

    qtest_quit(qts);
}

static void test_vga_attribute_dac(void)
{
    QTestState *qts = rv350_test_start();
    uint8_t r, g, b;

    qtest_outb(qts, 0x3c2, 0x23);

    /* Attribute index/data flip-flop. */
    qtest_outb(qts, 0x3c0, 0x10);
    qtest_outb(qts, 0x3c0, 0x41);
    g_assert_cmphex(qtest_inb(qts, 0x3c1), ==, 0x41);

    /* DAC write index 1, then read it back through the read index. */
    qtest_outb(qts, 0x3c8, 1);
    qtest_outb(qts, 0x3c9, 0x3f);
    qtest_outb(qts, 0x3c9, 0x00);
    qtest_outb(qts, 0x3c9, 0x15);
    qtest_outb(qts, 0x3c7, 1);
    r = qtest_inb(qts, 0x3c9);
    g = qtest_inb(qts, 0x3c9);
    b = qtest_inb(qts, 0x3c9);
    g_assert_cmphex(r, ==, 0x3f);
    g_assert_cmphex(g, ==, 0x00);
    g_assert_cmphex(b, ==, 0x15);

    qtest_quit(qts);
}

static void test_vga_input_status_flipflop(void)
{
    QTestState *qts = rv350_test_start();
    uint8_t status;

    qtest_outb(qts, 0x3c2, 0x23);

    /*
     * Prepare an attribute index, then let Input Status 1 reset the
     * index/data flip-flop as real VGA hardware does.
     */
    qtest_outb(qts, 0x3c0, 0x11);
    status = qtest_inb(qts, 0x3da);
    g_assert_cmphex(status & ~0x09, ==, 0);

    qtest_outb(qts, 0x3c0, 0x22); /* re-index (flip-flop was reset) */
    qtest_outb(qts, 0x3c0, 0x33); /* write ar[2] */
    g_assert_cmphex(qtest_inb(qts, 0x3c1), ==, 0x33);

    qtest_quit(qts);
}

static void test_vga_reset(void)
{
    QTestState *qts = rv350_test_start();
    QDict *resp;

    qtest_outb(qts, 0x3c4, 0x02);
    qtest_outb(qts, 0x3c5, 0x0f);
    qtest_outb(qts, 0x3ce, 0x05);
    qtest_outb(qts, 0x3cf, 0x10);

    resp = qtest_qmp(qts, "{'execute': 'system_reset'}");
    qobject_unref(resp);
    qtest_qmp_eventwait(qts, "RESET");

    g_assert_cmphex(qtest_inb(qts, 0x3c4), ==, 0x00);
    g_assert_cmphex(qtest_inb(qts, 0x3ce), ==, 0x00);

    qtest_quit(qts);
}

static void test_vga_rv350_arbitration(void)
{
    QTestState *qts = rv350_test_start();
    const size_t fb_size = 640 * 480 * 4;
    uint32_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-vga-arbitration.ppm", NULL);
    size_t i;

    for (i = 0; i < fb_size / 4; i++) {
        fb[i] = 0x00ff0000;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, 0, 640);
    rv350_check_screendump(qts, path, 640, 480, 0xff, 0x00, 0x00);

    /* A legacy VGA CRTC write must hand the console to VGACommonState. */
    qtest_outb(qts, 0x3c2, 0x23);
    qtest_outb(qts, 0x3d4, 0x00);
    qtest_outb(qts, 0x3d5, 0x00);

    /* An RV350 CRTC MMIO write must hand it back to the RV350 path. */
    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, 0, 640);
    rv350_check_screendump(qts, path, 640, 480, 0xff, 0x00, 0x00);

    g_free(path);
    qtest_quit(qts);
}

static void test_vga_startup_sequence(void)
{
    QTestState *qts = rv350_test_start();
    const uint64_t mmio = RV350_TEST_MMIO_BASE;
    const size_t fb_size = 640 * 480 * 4;
    uint32_t *fb = g_malloc(fb_size);
    char *path = g_build_filename(g_get_tmp_dir(),
                                  "rv350-vga-startup.ppm", NULL);
    size_t i;

    /*
     * Replay the mixed MMIO + legacy VGA access pattern observed while the
     * 56214 ROM initializes the display.  This must not leave the console
     * stuck on a stale RV350 surface.
     */
    qtest_writel(qts, mmio + RV350_REG_CRTC_GEN_CNTL, 0x04000200);
    qtest_outb(qts, 0x3c2, 0x05);
    (void)qtest_inb(qts, 0x3da);
    (void)qtest_inb(qts, 0x3ba);
    qtest_outb(qts, 0x3c0, 0x00);
    qtest_outb(qts, 0x3c4, 0x01);
    qtest_outb(qts, 0x3c5, 0x20);

    for (i = 0; i < fb_size / 4; i++) {
        fb[i] = 0x00ff0000;
    }
    rv350_memwrite(qts, RV350_TEST_VRAM_BASE, fb, fb_size);
    g_free(fb);

    rv350_config_crtc(qts, RV350_CRTC_PIX_WIDTH_32BPP, 0, 640);
    rv350_check_screendump(qts, path, 640, 480, 0xff, 0x00, 0x00);

    g_free(path);
    qtest_quit(qts);
}

static void test_rom_mapping(void)
{
    const char *rom = getenv("RV350_ROM");
    QTestState *qts;
    uint8_t pci_header[16];
    uint8_t pointer_bytes[2];
    unsigned pci_header_offset;

    if (!rom || !g_file_test(rom, G_FILE_TEST_IS_REGULAR)) {
        g_test_skip("set RV350_ROM to an RV350 VBIOS image");
        return;
    }

    qts = qtest_initf("-machine pc -vga none "
                      "-device rv350-vga,addr=03.0,romfile=%s", rom);

    rv350_cfg_writel(qts, PCI_ROM_ADDRESS,
                     RV350_TEST_ROM_BASE | PCI_ROM_ADDRESS_ENABLE);
    rv350_cfg_writew(qts, PCI_COMMAND,
                     PCI_COMMAND_IO | PCI_COMMAND_MEMORY);
    g_assert_cmphex(rv350_cfg_readl(qts, PCI_ROM_ADDRESS) &
                    PCI_ROM_ADDRESS_MASK, ==, RV350_TEST_ROM_BASE);

    g_assert_cmphex(qtest_readl(qts, RV350_TEST_ROM_BASE) & 0xffff, ==,
                    0xaa55);

    /*
     * Follow the x86 ROM header pointer at 0x18.  It points at the PCIR
     * structure, whose position is not fixed across vendor ROM layouts.
     */
    qtest_memread(qts, RV350_TEST_ROM_BASE + 0x18, pointer_bytes,
                  sizeof(pointer_bytes));
    pci_header_offset = pointer_bytes[0] | (pointer_bytes[1] << 8);
    g_assert_cmpuint(pci_header_offset, <, 0x10000);
    qtest_memread(qts, RV350_TEST_ROM_BASE + pci_header_offset, pci_header,
                  sizeof(pci_header));
    g_assert_true(memcmp(pci_header, "PCIR", 4) == 0);
    g_assert_cmphex(pci_header[4] | (pci_header[5] << 8), ==, 0x1002);
    g_assert_cmphex(pci_header[6] | (pci_header[7] << 8), ==, 0x4150);

    qtest_quit(qts);
}

static void test_idct_idle(void)
{
    QTestState *qts = rv350_test_start();
    uint64_t mmio = RV350_TEST_MMIO_BASE;
    QDict *resp;

    /* RV350: IDCT_STATUS bit 31 is IDLE, bit 30 is PIO_READY. */
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1fb4), ==, 0x80000000);
    g_assert_cmphex(qtest_readb(qts, mmio + 0x1fb7), ==, 0x80);
    qtest_writel(qts, mmio + 0x1fb4, 0xffffffff);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1fb4), ==, 0x80000000);

    /* Programming an empty ring must not make the engine busy. */
    qtest_writel(qts, mmio + 0x1f94, 0x80000000);
    qtest_writel(qts, mmio + 0x1f9c, 0x00800010);
    qtest_writel(qts, mmio + 0x1fa0, 0x00800010);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1f9c), ==, 0x10);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1fa0), ==, 0x10);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1fb4), ==, 0x80000000);
    qtest_writel(qts, mmio + 0x1f94, 0);
    qtest_writel(qts, mmio + 0x1f9c, 0x20);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1f9c), ==, 0x10);

    /* Unsupported work stays busy; neither polling nor CP reset completes it. */
    qtest_writel(qts, mmio + 0x1fa0, 0x20);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1fb4), ==, 0);
    qtest_clock_step(qts, 1000000000);
    qtest_writel(qts, mmio + RV350_REG_RBBM_RESET, 1);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1fb4), ==, 0);
    qtest_writel(qts, mmio + RV350_REG_RBBM_RESET, 1u << 14);
    qtest_writel(qts, mmio + RV350_REG_RBBM_RESET, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1fb4), ==, 0x80000000);

    qtest_writel(qts, mmio + 0x1fb0, 0);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1fb4), ==, 0);
    resp = qtest_qmp(qts, "{'execute': 'system_reset'}");
    qobject_unref(resp);
    qtest_qmp_eventwait(qts, "RESET");
    rv350_map_bars(qts);
    g_assert_cmphex(qtest_readl(qts, mmio + 0x1fb4), ==, 0x80000000);
    qtest_quit(qts);
}

static void test_device_reset(void)
{
    QTestState *qts = rv350_test_start();
    QDict *resp;

    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_BIOS_0,
                 0xdeadbeef);
    qtest_writel(qts, RV350_TEST_MMIO_BASE + RV350_REG_GEN_INT_CNTL, 1);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_BIOS_0), ==, 0xdeadbeef);

    resp = qtest_qmp(qts, "{'execute': 'system_reset'}");
    qobject_unref(resp);
    qtest_qmp_eventwait(qts, "RESET");

    /* BARs may be cleared by the reset; program them again before probing. */
    rv350_map_bars(qts);

    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_BIOS_0), ==, 0);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_GEN_INT_CNTL), ==, 0);
    g_assert_cmphex(qtest_readl(qts, RV350_TEST_MMIO_BASE +
                                RV350_REG_MEMSIZE), ==, RV350_TEST_VRAM_SIZE);

    qtest_quit(qts);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);

    if (!qtest_has_device("rv350-vga")) {
        return 0;
    }

    qtest_add_func("/rv350/pci/config", test_pci_config);
    qtest_add_func("/rv350/pci/bar-sizes", test_bar_sizes);
    qtest_add_func("/rv350/pci/readonly", test_pci_config_readonly);
    qtest_add_func("/rv350/pci/io-bar-alias", test_io_bar_alias);
    qtest_add_func("/rv350/access/logging", test_access_logging);
    qtest_add_func("/rv350/mmio/identity-and-scratch",
                   test_mmio_identity_and_scratch);
    qtest_add_func("/rv350/idct/idle", test_idct_idle);
    qtest_add_func("/rv350/vram/read-write", test_vram_read_write);
    qtest_add_func("/rv350/ddc/edid", test_ddc_edid);
    qtest_add_func("/rv350/pll/registers", test_pll_registers);
    qtest_add_func("/rv350/mc/indirect", test_mc_indirect);
    qtest_add_func("/rv350/mc/idle-masks", test_mc_idle_masks);
    qtest_add_func("/rv350/mc/ready-sequence", test_mc_ready_sequence);
    qtest_add_func("/rv350/mmio/indirect", test_mmio_indirect);
    qtest_add_func("/rv350/pci/gart-registers", test_pci_gart_registers);
    qtest_add_func("/rv350/2d/fill-8bpp", test_2d_fill_8bpp);
    qtest_add_func("/rv350/2d/fill-15bpp", test_2d_fill_15bpp);
    qtest_add_func("/rv350/2d/fill-16bpp", test_2d_fill_16bpp);
    qtest_add_func("/rv350/2d/fill-24bpp", test_2d_fill_24bpp);
    qtest_add_func("/rv350/2d/fill-32bpp", test_2d_fill_32bpp);
    qtest_add_func("/rv350/2d/blackness-whiteness",
                   test_2d_fill_blackness_whiteness);
    qtest_add_func("/rv350/2d/write-mask", test_2d_write_mask);
    qtest_add_func("/rv350/2d/scissor", test_2d_scissor);
    qtest_add_func("/rv350/2d/vram-start", test_2d_vram_start);
    qtest_add_func("/rv350/2d/vram-end", test_2d_vram_end);
    qtest_add_func("/rv350/2d/invalid-datatype", test_2d_invalid_datatype);
    qtest_add_func("/rv350/2d/tiling-reject", test_2d_tiling);
    qtest_add_func("/rv350/2d/reset", test_2d_reset);
    qtest_add_func("/rv350/2d/mmio-indirect", test_2d_mmio_indirect);
    qtest_add_func("/rv350/2d/display", test_2d_display_integration);
    qtest_add_func("/rv350/2d/rop3-pattern", test_2d_rop3_pattern);
    qtest_add_func("/rv350/2d/unsupported-rop", test_2d_unsupported_rop);
    qtest_add_func("/rv350/2d/15bpp-bit15", test_2d_15bpp_bit15);
    qtest_add_func("/rv350/2d/24bpp-pitch", test_2d_24bpp_pitch);
    qtest_add_func("/rv350/2d/32bpp-xbyte", test_2d_32bpp_xbyte);
    qtest_add_func("/rv350/2d/scissor-edge", test_2d_scissor_edge);
    qtest_add_func("/rv350/2d/coord-overflow", test_2d_coord_overflow);
    qtest_add_func("/rv350/2d/trigger-matrix", test_2d_trigger_matrix);
    qtest_add_func("/rv350/2d/blit-srcopy", test_2d_blit_srcopy);
    qtest_add_func("/rv350/2d/blit-reverse", test_2d_blit_reverse);
    qtest_add_func("/rv350/2d/blit-overlap", test_2d_blit_overlap);
    qtest_add_func("/rv350/2d/blit-rop3", test_2d_blit_rop3);
    qtest_add_func("/rv350/2d/blit-formats", test_2d_blit_formats);
    qtest_add_func("/rv350/2d/blit-clip-bounds", test_2d_blit_clip_bounds);
    qtest_add_func("/rv350/2d/default-surface", test_2d_default_surface);
    qtest_add_func("/rv350/2d/readback-masks", test_2d_readback_masks);
    qtest_add_func("/rv350/2d/reset-stale", test_2d_reset_stale);
    qtest_add_func("/rv350/2d/vram-last-byte-8bpp",
                   test_2d_vram_last_byte_8bpp);
    qtest_add_func("/rv350/2d/rect-prevalidate", test_2d_rect_prevalidate);
    qtest_add_func("/rv350/cp/ring-fill", test_cp_ring_fill);
    qtest_add_func("/rv350/cp/ring-wrap", test_cp_ring_wrap);
    qtest_add_func("/rv350/cp/ib-fill", test_cp_ib_fill);
    qtest_add_func("/rv350/cp/ring-ib-complete",
                   test_cp_ring_ib_complete);
    qtest_add_func("/rv350/cp/gart-ring", test_cp_gart_ring);
    qtest_add_func("/rv350/cp/resync", test_cp_resync);
    qtest_add_func("/rv350/cp/errors", test_cp_errors);
    qtest_add_func("/rv350/cp/packet1-packet2", test_cp_packet1_packet2);
    qtest_add_func("/rv350/cp/wait-for-idle", test_cp_wait_for_idle);
    qtest_add_func("/rv350/3d/triangle-embedded",
                   test_3d_triangle_embedded);
    qtest_add_func("/rv350/3d/triangle-vbptr", test_3d_triangle_vbptr);
    qtest_add_func("/rv350/3d/tcl-reject", test_3d_tcl_reject);
    qtest_add_func("/rv350/3d/display", test_3d_display);
    qtest_add_func("/rv350/3d/vertex-byte-normalize",
                   test_3d_vertex_byte_normalize);
    qtest_add_func("/rv350/3d/vertex-swizzle", test_3d_vertex_swizzle);
    qtest_add_func("/rv350/3d/vertex-program", test_3d_vertex_program);
    qtest_add_func("/rv350/3d/vertex-program-interleaved",
                   test_3d_vertex_program_interleaved);
    qtest_add_func("/rv350/3d/triangle-strip", test_3d_triangle_strip);
    qtest_add_func("/rv350/3d/flat-shading", test_3d_flat_shading);
    qtest_add_func("/rv350/3d/rs-route", test_3d_rs_route);
    qtest_add_func("/rv350/3d/cull", test_3d_cull);
    qtest_add_func("/rv350/3d/clip-near", test_3d_clip_near);
    qtest_add_func("/rv350/3d/us-multinode", test_3d_us_multinode);
    qtest_add_func("/rv350/3d/texture-mipmap", test_3d_texture_mipmap);
    qtest_add_func("/rv350/3d/indexed-draw", test_3d_indexed_draw);
    qtest_add_func("/rv350/3d/texture-rgba8", test_3d_texture_rgba8);
    qtest_add_func("/rv350/3d/texture-tiled", test_3d_texture_tiled);
    qtest_add_func("/rv350/3d/point-texture", test_3d_point_texture);
    qtest_add_func("/rv350/3d/fragment-mov", test_3d_fragment_mov);
    qtest_add_func("/rv350/3d/fragment-mad", test_3d_fragment_mad);
    qtest_add_func("/rv350/3d/depth-test", test_3d_depth_test);
    qtest_add_func("/rv350/3d/alpha-blend", test_3d_alpha_blend);
    qtest_add_func("/rv350/3d/render-target-formats",
                   test_3d_render_target_formats);
    qtest_add_func("/rv350/3d/stencil", test_3d_stencil);
    qtest_add_func("/rv350/3d/z-stencil-blend", test_3d_z_stencil_blend);
    qtest_add_func("/rv350/3d/invalid-vbpntr", test_3d_invalid_vbpntr);
    qtest_add_func("/rv350/vga/sequencer-graphics",
                   test_vga_sequencer_graphics);
    qtest_add_func("/rv350/vga/crtc-lock", test_vga_crtc_lock);
    qtest_add_func("/rv350/vga/attribute-dac", test_vga_attribute_dac);
    qtest_add_func("/rv350/vga/input-status", test_vga_input_status_flipflop);
    qtest_add_func("/rv350/vga/reset", test_vga_reset);
    qtest_add_func("/rv350/vga/rv350-arbitration",
                   test_vga_rv350_arbitration);
    qtest_add_func("/rv350/vga/startup-sequence",
                   test_vga_startup_sequence);
    qtest_add_func("/rv350/display/scanout-16bpp-microtiled",
                   test_display_scanout_16bpp_microtiled);
    qtest_add_func("/rv350/display/scanout-8bpp",
                   test_display_scanout_8bpp);
    qtest_add_func("/rv350/display/scanout-8bpp-palette-max",
                   test_display_scanout_8bpp_palette_max);
    qtest_add_func("/rv350/display/scanout-15bpp",
                   test_display_scanout_15bpp);
    qtest_add_func("/rv350/display/scanout-15bpp-rgb",
                   test_display_scanout_15bpp_rgb);
    qtest_add_func("/rv350/display/scanout-16bpp",
                   test_display_scanout_16bpp);
    qtest_add_func("/rv350/display/scanout-16bpp-rgb",
                   test_display_scanout_16bpp_rgb);
    qtest_add_func("/rv350/display/scanout-24bpp",
                   test_display_scanout_24bpp);
    qtest_add_func("/rv350/display/scanout-24bpp-bgr",
                   test_display_scanout_24bpp_bgr);
    qtest_add_func("/rv350/display/scanout-32bpp",
                   test_display_scanout_32bpp);
    qtest_add_func("/rv350/display/scanout-32bpp-tiled",
                   test_display_scanout_32bpp_tiled);
    qtest_add_func("/rv350/display/scanout-32bpp-xbits",
                   test_display_scanout_32bpp_xbits);
    qtest_add_func("/rv350/regs/scratch-writeback", test_scratch_writeback);
    qtest_add_func("/rv350/regs/surface-macro-tile", test_surface_macro_tile);
    qtest_add_func("/rv350/regs/surface-micro-tile", test_surface_micro_tile);
    qtest_add_func("/rv350/regs/dma-gui", test_dma_gui);
    qtest_add_func("/rv350/2d/datatype-alias", test_2d_datatype_alias);
    qtest_add_func("/rv350/cp/paint-multi", test_cp_paint_multi);
    qtest_add_func("/rv350/cp/hostdata", test_cp_hostdata);
    qtest_add_func("/rv350/cp/trans-bitblt", test_cp_trans_bitblt);
    qtest_add_func("/rv350/display/cursor", test_display_cursor);
    qtest_add_func("/rv350/display/cursor-bounds",
                    test_display_cursor_bounds);
    qtest_add_func("/rv350/display/cursor-argb-position",
                   test_display_cursor_argb_position);
    qtest_add_func("/rv350/display/offset", test_crtc_offset);
    qtest_add_func("/rv350/display/pitch", test_crtc_pitch);
    qtest_add_func("/rv350/display/offset-pitch", test_display_offset_pitch);
    qtest_add_func("/rv350/display/crtc2", test_display_scanout_crtc2);
    qtest_add_func("/rv350/display/vblank-dynamic", test_vblank_dynamic);
    qtest_add_func("/rv350/rom/mapping", test_rom_mapping);
    qtest_add_func("/rv350/reset/device", test_device_reset);
    qtest_add_func("/rv350/reset/lifecycle", test_reset_lifecycle);

    return g_test_run();
}
