/*
 * ATI RV350 register map (implemented subset)
 *
 * Sources:
 *  - Linux drivers/gpu/drm/radeon/radeon_reg.h
 *      Common Radeon MMIO offsets, CP ring registers and PCI config mirror.
 *  - Linux drivers/gpu/drm/radeon/r300_reg.h
 *  - Linux drivers/gpu/drm/radeon/r300.c
 *      R300/RV350 memory-controller and GPU-idle semantics.
 *  - Linux include/drm/drm_pciids.h
 *      1002:4150 is CHIP_RV350.
 *  - pci.ids
 *      1002:4150 = RV350 [Radeon 9550/9600/X1050 Series]; subsystem
 *      1002:0002 = R9600 Pro primary (Asus OEM for HP).
 *  - R200Sample inc/asic_reg/rv350d.h and rv350mask.h
 *      IDCT register indices (dwords), IDLE and software-reset bits.
 *      https://github.com/metarutaiga/R200Sample/tree/main/inc/asic_reg
 *
 * The register addresses below are the documented Radeon MMIO offsets.  Do not
 * copy Rage 128/RV100 offsets from hw/display/ati_regs.h into this map: that
 * device uses a different generation and, for example, places its PM4 block
 * at 0x0700 with different semantics.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_RV350_REGS_H
#define HW_DISPLAY_RV350_REGS_H

/* Misc / configuration registers. */
#define RV350_REG_MM_INDEX                  0x0000
#define RV350_REG_MM_DATA                   0x0004
#define RV350_REG_CLOCK_CNTL_INDEX          0x0008
#define RV350_REG_CLOCK_CNTL_DATA           0x000c

#define RV350_REG_BIOS_0_SCRATCH            0x0010
#define RV350_REG_BIOS_1_SCRATCH            0x0014
#define RV350_REG_BIOS_2_SCRATCH            0x0018
#define RV350_REG_BIOS_3_SCRATCH            0x001c
#define RV350_REG_BIOS_4_SCRATCH            0x0020
#define RV350_REG_BIOS_5_SCRATCH            0x0024
#define RV350_REG_BIOS_6_SCRATCH            0x0028
#define RV350_REG_BIOS_7_SCRATCH            0x002c

#define RV350_REG_GEN_INT_CNTL              0x0040
#define RV350_REG_GEN_INT_STATUS            0x0044

#define RV350_REG_CRTC_GEN_CNTL             0x0050
#define RV350_REG_CRTC_EXT_CNTL             0x0054
#define RV350_REG_DAC_CNTL                  0x0058
#define RV350_REG_CRTC_STATUS               0x005c

#define RV350_REG_GPIO_VGA_DDC              0x0060
#define RV350_REG_GPIO_DVI_DDC              0x0064
#define RV350_REG_GPIO_MONID                0x0068

#define RV350_REG_PALETTE_INDEX             0x00b0
#define RV350_REG_PALETTE_DATA              0x00b4
#define RV350_REG_PALETTE_30_DATA           0x00b8

#define RV350_REG_CONFIG_CNTL               0x00e0
#define RV350_REG_CONFIG_XSTRAP             0x00e4
#define RV350_REG_CONFIG_BONDS              0x00e8
#define RV350_REG_RBBM_SOFT_RESET           0x00f0
#define RV350_SOFT_RESET_CP                 (1u << 0)
#define RV350_SOFT_RESET_IDCT               (1u << 14)
#define RV350_REG_CONFIG_MEMSIZE            0x00f8

#define RV350_REG_CONFIG_APER_0_BASE        0x0100
#define RV350_REG_CONFIG_APER_1_BASE        0x0104
#define RV350_REG_CONFIG_APER_SIZE          0x0108
#define RV350_REG_CONFIG_REG_1_BASE         0x010c
#define RV350_REG_CONFIG_REG_APER_SIZE      0x0110

#define RV350_REG_HOST_PATH_CNTL            0x0130
#define RV350_REG_SCRATCH_01EC              0x01ec
#define RV350_REG_SCRATCH_057C              0x057c
#define RV350_REG_GUI_SCRATCH_0             0x15e0
#define RV350_REG_GUI_SCRATCH_1             0x15e4
#define RV350_REG_GUI_SCRATCH_2             0x15e8
#define RV350_REG_GUI_SCRATCH_3             0x15ec
#define RV350_REG_GUI_SCRATCH_4             0x15f0
#define RV350_REG_GUI_SCRATCH_5             0x15f4
#define RV350_REG_GUI_SCRATCH_7             0x15fc

/* RV350 IDCT command queue; distinct from the earlier Radeon IDCT port. */
#define RV350_REG_IDCT_RB_CONTROL           0x1f94
#define RV350_REG_IDCT_RB_RPTR              0x1f9c
#define RV350_REG_IDCT_RB_WPTR              0x1fa0
#define RV350_REG_IDCT_COEF_DATA            0x1fb0
#define RV350_REG_IDCT_STATUS               0x1fb4
#define RV350_IDCT_RB_PTR_MASK              0x007fffffu
#define RV350_IDCT_RB_RPTR_WR_ENA           (1u << 31)
#define RV350_IDCT_IDLE                     (1u << 31)
#define RV350_REG_MEM_CNTL                  0x0140
#define RV350_REG_MEM_TIMING_CNTL           0x0144
#define RV350_REG_MC_FB_LOCATION            0x0148
#define RV350_REG_MC_AGP_LOCATION           0x014c
#define RV350_REG_MC_STATUS                 0x0150
#define RV350_REG_MEM_SDRAM_MODE_REG        0x0158
#define RV350_REG_MC_READ_CNTL_AB           0x017c
#define RV350_REG_AIC_CNTL                  0x01d0
#define RV350_REG_AIC_PT_BASE               0x01d8
#define RV350_REG_AIC_LO_ADDR               0x01dc
#define RV350_REG_AIC_HI_ADDR               0x01e0
#define RV350_REG_MC_IND_INDEX              0x01f8
#define RV350_REG_MC_IND_DATA               0x01fc

/* Primary CRTC (the RV350 uses the same layout as earlier Radeon CRTC1). */
#define RV350_REG_CRTC_H_TOTAL_DISP         0x0200
#define RV350_REG_CRTC_H_SYNC_STRT_WID      0x0204
#define RV350_REG_CRTC_V_TOTAL_DISP         0x0208
#define RV350_REG_CRTC_V_SYNC_STRT_WID      0x020c
#define RV350_REG_CRTC_VLINE_CRNT_VLINE     0x0210
#define RV350_REG_CRTC_CRNT_FRAME           0x0214
#define RV350_REG_CRTC_GUI_TRIG_VLINE       0x0218
#define RV350_REG_CRTC_OFFSET               0x0224
#define RV350_REG_CRTC_OFFSET_CNTL          0x0228
#define RV350_REG_CRTC_PITCH                0x022c
#define RV350_REG_DISPLAY_BASE_ADDR         0x023c

#define RV350_REG_CUR_OFFSET                0x0260
#define RV350_REG_CUR_HORZ_VERT_POSN        0x0264
#define RV350_REG_CUR_HORZ_VERT_OFF         0x0268
#define RV350_REG_CUR_CLR0                  0x026c
#define RV350_REG_CUR_CLR1                  0x0270

/* Secondary CRTC. */
#define RV350_REG_CRTC2_H_TOTAL_DISP        0x0300
#define RV350_REG_CRTC2_H_SYNC_STRT_WID     0x0304
#define RV350_REG_CRTC2_V_TOTAL_DISP        0x0308
#define RV350_REG_CRTC2_V_SYNC_STRT_WID     0x030c
#define RV350_REG_CRTC2_VLINE_CRNT_VLINE    0x0310
#define RV350_REG_CRTC2_CRNT_FRAME          0x0314
#define RV350_REG_CRTC2_GUI_TRIG_VLINE      0x0318
#define RV350_REG_CRTC2_OFFSET              0x0324
#define RV350_REG_CRTC_TILE_X0_Y0            0x0350
#define RV350_REG_CRTC2_TILE_X0_Y0           0x0358

#define RV350_REG_CRTC2_OFFSET_CNTL         0x0328
#define RV350_REG_CRTC2_PITCH               0x032c
#define RV350_REG_CRTC2_GEN_CNTL            0x03f8
#define RV350_REG_CRTC2_STATUS              0x03fc

/*
 * CP (command processor) ring interface.  These offsets are shared by the
 * R100..R500 Radeon generation; RV350 uses the R300-style packet encoding.
 * Phase 1 stores them but does not fetch or execute packets yet.
 */
#define RV350_REG_CP_RB_BASE                0x0700
#define RV350_REG_CP_RB_CNTL                0x0704
#define RV350_REG_CP_RB_RPTR_ADDR           0x070c
#define RV350_REG_CP_RB_RPTR                0x0710
#define RV350_REG_CP_RB_WPTR                0x0714
#define RV350_REG_CP_RB_WPTR_DELAY          0x0718
#define RV350_REG_CP_RB_RPTR_WR             0x071c
#define RV350_REG_CP_IB_BASE                0x0738
#define RV350_REG_CP_IB_BUFSZ               0x073c
#define RV350_REG_CP_CSQ_CNTL               0x0740
#define RV350_REG_CP_CSQ_MODE               0x0744
/* Scratch register write-back: base address and per-register enable mask. */
#define RV350_REG_SCRATCH_UMSK              0x0770
#define RV350_REG_SCRATCH_ADDR              0x0774
#define RV350_REG_CP_RESYNC_ADDR            0x0778
#define RV350_REG_CP_RESYNC_DATA            0x077c
#define RV350_REG_CP_CSQ_ADDR               0x07f0
#define RV350_REG_CP_CSQ_DATA               0x07f4
#define RV350_REG_CP_CSQ_STAT               0x07f8
#define RV350_REG_CP_CSQ2_STAT              0x07fc

/*
 * Bus-master DMA engines (DMA_GUI_* and DMA_VID_* in radeon_reg.h).  Writing
 * the table address starts a chain of 16-byte descriptors: source address,
 * destination address, command, reserved.  The status registers report the
 * number of free queue entries, which Catalyst expects to be 2 and 8.
 */
#define RV350_REG_DMA_GUI_TABLE_ADDR         0x0780
#define RV350_REG_DMA_GUI_STATUS             0x0790
#define RV350_REG_DMA_VID_TABLE_ADDR         0x07a0
#define RV350_REG_DMA_VID_STATUS             0x07b0
#define RV350_DMA_BYTE_COUNT_MASK            0x001fffffu
#define RV350_DMA_INTDIS                     (1u << 30)
#define RV350_DMA_EOL                        (1u << 31)
#define RV350_DMA_MODE_MASK                  0x3fe00000u
#define RV350_DMA_MAX_DESCRIPTORS            4096

/*
 * HDP surfaces: CPU accesses to [LOWER, UPPER] in the framebuffer aperture
 * are linear, and the HDP converts them to the tiled layout in VRAM.
 * SURFACEn_INFO holds the pitch in units of 8 bytes and the tiling mode.
 */
#define RV350_REG_SURFACE_CNTL              0x0b00
#define RV350_REG_SURFACE0_LOWER_BOUND      0x0b04
#define RV350_REG_SURFACE_LAST              0x0b7c
#define RV350_SURF_TRANSLATION_DIS          (1u << 8)
#define RV350_SURF_PITCH_MASK               0x1fffu
#define RV350_SURF_TILE_COLOR_MACRO         (1u << 16)
#define RV350_SURF_TILE_COLOR_MICRO         (1u << 17)
#define RV350_NUM_SURFACES                  8

#define RV350_REG_RBBM_STATUS               0x0e40

/* R3xx color cache: DC_FINISH sends a completion signal to the CP. */
#define RV350_REG_RB3D_DSTCACHE_CTLSTAT     0x4e4c
#define RV350_RB3D_DC_FINISH                (1u << 4)

/* RBBM_STATUS: free FIFO entries in [6:0], GUI active in bit 31. */
#define RV350_RBBM_FIFOCNT_MASK             0x0000007f
#define RV350_RBBM_ACTIVE                   (1u << 31)
#define RV350_RBBM_IDLE_FIFO                64

/*
 * The Radeon exposes a read-only copy of PCI configuration space at
 * 0x0f00..0x0fff (radeon_reg.h: RADEON_PCI_GART_PAGE / PCI register block).
 */
#define RV350_REG_PCI_CONFIG_MIRROR         0x0f00
#define RV350_REG_PCI_CONFIG_MIRROR_SIZE    0x0100

/*
 * Indirect PLL register numbers, written to CLOCK_CNTL_INDEX[5:0].
 * Source: radeon_reg.h RADEON_PPLL_*, RADEON_P2PLL_*, RADEON_*_CNTL.
 */
#define RV350_PLL_PPLL_CNTL                 0x02
#define RV350_PLL_PPLL_REF_DIV              0x03
#define RV350_PLL_PPLL_DIV_0                0x04
#define RV350_PLL_PPLL_DIV_1                0x05
#define RV350_PLL_PPLL_DIV_2                0x06
#define RV350_PLL_PPLL_DIV_3                0x07
#define RV350_PLL_VCLK_ECP_CNTL             0x08
#define RV350_PLL_HTOTAL_CNTL               0x09
#define RV350_PLL_M_SPLL_REF_FB_DIV         0x0a
#define RV350_PLL_SPLL_CNTL                 0x0c
#define RV350_PLL_SCLK_CNTL                 0x0d
#define RV350_PLL_MPLL_CNTL                 0x0e
#define RV350_PLL_MCLK_CNTL                 0x12
#define RV350_PLL_PLL_TEST_CNTL             0x13
#define RV350_PLL_PLL_PWRMGT_CNTL           0x15
#define RV350_PLL_SCLK_CNTL2                0x1e
#define RV350_PLL_P2PLL_CNTL                0x2a
#define RV350_PLL_P2PLL_REF_DIV             0x2b
#define RV350_PLL_P2PLL_DIV_0               0x2c
#define RV350_PLL_PIXCLKS_CNTL              0x2d
#define RV350_PLL_HTOTAL2_CNTL              0x2e
#define RV350_PLL_SCLK_MORE_CNTL            0x35

#define RV350_CLOCK_CNTL_INDEX_MASK          0x3f
#define RV350_PLL_WR_EN                      (1u << 7)
#define RV350_PLL_DIV_SEL_MASK               (3u << 8)

#define RV350_PPLL_RESET                     (1u << 0)
#define RV350_PPLL_SLEEP                     (1u << 1)
#define RV350_PPLL_PVG_MASK                  (7u << 11)
#define RV350_PPLL_ATOMIC_UPDATE_EN          (1u << 16)
#define RV350_PPLL_VGA_ATOMIC_UPDATE_EN      (1u << 17)
#define RV350_PPLL_ATOMIC_UPDATE_VSYNC       (1u << 18)

#define RV350_PPLL_REF_DIV_MASK              0x000003ff
#define RV350_PPLL_REF_DIV_ACC_MASK          (0x3ffu << 18)
#define RV350_PPLL_REF_DIV_ACC_SHIFT         18
#define RV350_PPLL_ATOMIC_UPDATE_R           (1u << 15)
#define RV350_PPLL_ATOMIC_UPDATE_W           (1u << 15)
#define RV350_PPLL_FB_DIV_MASK               0x000007ff
#define RV350_PPLL_POST_DIV_MASK             0x00070000
#define RV350_PPLL_POST_DIV_SHIFT            16

#define RV350_VCLK_SRC_SEL_MASK              0x03
#define RV350_VCLK_SRC_SEL_PPLLCLK           0x03
#define RV350_PIX2CLK_SRC_SEL_MASK           0x03
#define RV350_PIX2CLK_SRC_SEL_P2PLLCLK       0x03

#define RV350_DAC_8BIT_EN                    (1u << 8)
#define RV350_MC_IND_ADDR_MASK               0x3f
#define RV350_MC_IND_WR_EN                   (1u << 8)

/* R100 PCI GART.  AGP cards presented as PCI use this path. */
#define RV350_PCIGART_TRANSLATE_EN           (1u << 0)
#define RV350_PAGE_SIZE                      4096

/* MEM_CNTL bits used by r300_mc_init(). */
#define RV350_MEM_CNTL_CHANNEL_MASK         0x00000003
#define RV350_MEM_CNTL_128BIT               0x00000001

/*
 * MC_STATUS idle bits.  Linux r300_mc_wait_for_idle() polls bit 4, while the
 * analyzed ati2mtag _vWaitMemoryIdle path polls bit 2 or bits 3:2 depending
 * on the adapter configuration.  Report all three to cover both observed
 * consumers.
 */
#define RV350_MC_STATUS_READY               0x3u
#define RV350_MC_STATUS_IDLE                (1u << 4)
#define RV350_MC_STATUS_IDLE_DRIVER_MASK    0x0cu

/* HOST_PATH_CNTL: RADEON_HDP_APER_CNTL (radeon_reg.h). */
#define RV350_HDP_APER_CNTL                 (1u << 23)

/* CRTC_GEN_CNTL bits (radeon_reg.h, RADEON_CRTC_*). */
#define RV350_CRTC_DBL_SCAN_EN              (1u << 0)
#define RV350_CRTC_INTERLACE_EN             (1u << 1)
#define RV350_CRTC_TILE_EN                  (1u << 15)
#define RV350_CRTC_MICRO_TILE_EN            (1u << 13)
#define RV350_CRTC_CUR_EN                   (1u << 16)
#define RV350_CRTC_CUR_MODE_SHIFT           20
#define RV350_CRTC_CUR_MODE_MASK            (7u << 20)
#define RV350_CRTC_CUR_MODE_MONO            0
#define RV350_CRTC_CUR_MODE_24BPP           2
#define RV350_CRTC_EXT_DISP_EN              (1u << 24)
#define RV350_CRTC_EN                       (1u << 25)
#define RV350_CRTC_DISP_REQ_EN_B            (1u << 26)
#define RV350_CRTC_PIX_WIDTH_SHIFT          8
#define RV350_CRTC_PIX_WIDTH_MASK           (0xfu << 8)
#define RV350_CRTC_PIX_WIDTH_4BPP           (1u << 8)
#define RV350_CRTC_PIX_WIDTH_8BPP           (2u << 8)
#define RV350_CRTC_PIX_WIDTH_15BPP          (3u << 8)
#define RV350_CRTC_PIX_WIDTH_16BPP          (4u << 8)
#define RV350_CRTC_PIX_WIDTH_24BPP          (5u << 8)
#define RV350_CRTC_PIX_WIDTH_32BPP          (6u << 8)

/* CRTC_EXT_CNTL bits. */
#define RV350_CRTC_EXT_DISPLAY_DIS          (1u << 10)

/* CRTC2_GEN_CNTL uses the same layout with the CRTC2 names. */
#define RV350_CRTC2_EXT_DISP_EN             (1u << 24)
#define RV350_CRTC2_EN                      (1u << 25)

/* GEN_INT_STATUS / CRTC_STATUS vblank bits (radeon_reg.h). */
#define RV350_GUI_IDLE_STAT                 (1u << 30)
#define RV350_CRTC_VBLANK_STAT              (1u << 0)
#define RV350_CRTC2_VBLANK_STAT             (1u << 9)
#define RV350_CRTC_VBLANK_CUR               (1u << 0)
#define RV350_CRTC_VBLANK_SAVE              (1u << 1)
#define RV350_CRTC2_VBLANK_CUR              (1u << 0)
#define RV350_CRTC2_VBLANK_SAVE             (1u << 1)

/* Display field masks. */
#define RV350_CRTC_H_TOTAL_MASK             0x000003ff
#define RV350_CRTC_H_DISP_MASK              0x01ff0000
#define RV350_CRTC_V_TOTAL_MASK             0x000007ff
#define RV350_CRTC_V_DISP_MASK              0x07ff0000
#define RV350_CRTC_PITCH_MASK               0x000007ff
#define RV350_CRTC_OFFSET_MASK              0x07ffffff

#endif /* HW_DISPLAY_RV350_REGS_H */
