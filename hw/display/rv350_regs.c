/*
 * ATI RV350 MMIO register core
 *
 * Only registers with a source-backed meaning are handled here.  Unknown
 * accesses are not silently made up: they are reported through QEMU's unimp /
 * guest-error logging paths and read as zero.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "rv350.h"
#include "rv350_regs.h"
#include "qemu/log.h"
#include "qemu/bswap.h"
#include "hw/core/cpu.h"
#include "hw/pci/pci.h"
#include "vga_regs.h"

static void rv350_scratch_write(RV350State *s, unsigned index, uint32_t value)
{
    s->regs.gui_scratch[index] = value;
    if ((s->regs.scratch_umsk & (1u << index)) &&
        rv350_writeback(s, s->regs.scratch_addr + index * 4, value) != 0) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "rv350: scratch %u write-back to 0x%08x failed\n",
                      index, s->regs.scratch_addr);
    }
}

/*
 * CP_RESYNC_DATA arms a scratch write, not a write to a GPU address.  The
 * color cache returns the sync on DC_FINISH (R3xx register guide, CB).
 * Catalyst uses a scratch index; Linux r420 uses the register byte offset.
 */
static void rv350_resync_arm(RV350State *s, uint32_t value)
{
    uint32_t index = s->regs.cp_resync_addr;

    if (index >= RV350_REG_GUI_SCRATCH_0 && index <= RV350_REG_GUI_SCRATCH_7 &&
        !(index & 3)) {
        index = (index - RV350_REG_GUI_SCRATCH_0) / 4;
    }
    s->regs.cp_resync_data = value;
    s->cp.resync_index = index;
    s->cp.resync_pending = index < ARRAY_SIZE(s->regs.gui_scratch);
}

/* Each surface has LOWER, UPPER and INFO dwords in a 16-byte block. */
static uint32_t *rv350_surface_reg(RV350State *s, hwaddr addr)
{
    unsigned index = (addr - RV350_REG_SURFACE_CNTL) / 16;

    switch (addr & 0xf) {
    case 0x4:
        return &s->regs.surface_lower[index];
    case 0x8:
        return &s->regs.surface_upper[index];
    case 0xc:
        return &s->regs.surface_info[index];
    default:
        return NULL;
    }
}

static const char *rv350_reg_name(hwaddr addr)
{
    switch (addr) {
    case RV350_REG_MM_INDEX:
        return "MM_INDEX";
    case RV350_REG_MM_DATA:
        return "MM_DATA";
    case RV350_REG_CLOCK_CNTL_INDEX:
        return "CLOCK_CNTL_INDEX";
    case RV350_REG_CLOCK_CNTL_DATA:
        return "CLOCK_CNTL_DATA";
    case RV350_REG_BIOS_0_SCRATCH ... RV350_REG_BIOS_7_SCRATCH:
        return "BIOS_SCRATCH";
    case RV350_REG_GEN_INT_CNTL:
        return "GEN_INT_CNTL";
    case RV350_REG_GEN_INT_STATUS:
        return "GEN_INT_STATUS";
    case RV350_REG_CRTC_GEN_CNTL:
        return "CRTC_GEN_CNTL";
    case RV350_REG_CRTC_EXT_CNTL:
        return "CRTC_EXT_CNTL";
    case RV350_REG_DAC_CNTL:
        return "DAC_CNTL";
    case RV350_REG_CRTC_STATUS:
        return "CRTC_STATUS";
    case RV350_REG_GPIO_VGA_DDC:
        return "GPIO_VGA_DDC";
    case RV350_REG_GPIO_DVI_DDC:
        return "GPIO_DVI_DDC";
    case RV350_REG_GPIO_MONID:
        return "GPIO_MONID";
    case RV350_REG_PALETTE_INDEX:
        return "PALETTE_INDEX";
    case RV350_REG_PALETTE_DATA:
        return "PALETTE_DATA";
    case RV350_REG_PALETTE_30_DATA:
        return "PALETTE_30_DATA";
    case RV350_REG_CONFIG_CNTL:
        return "CONFIG_CNTL";
    case RV350_REG_CONFIG_XSTRAP:
        return "CONFIG_XSTRAP";
    case RV350_REG_CONFIG_BONDS:
        return "CONFIG_BONDS";
    case RV350_REG_RBBM_SOFT_RESET:
        return "RBBM_SOFT_RESET";
    case RV350_REG_CONFIG_MEMSIZE:
        return "CONFIG_MEMSIZE";
    case RV350_REG_CONFIG_APER_0_BASE:
        return "CONFIG_APER_0_BASE";
    case RV350_REG_CONFIG_APER_1_BASE:
        return "CONFIG_APER_1_BASE";
    case RV350_REG_CONFIG_APER_SIZE:
        return "CONFIG_APER_SIZE";
    case RV350_REG_CONFIG_REG_1_BASE:
        return "CONFIG_REG_1_BASE";
    case RV350_REG_CONFIG_REG_APER_SIZE:
        return "CONFIG_REG_APER_SIZE";
    case RV350_REG_SCRATCH_01EC:
        return "SCRATCH_01EC";
    case RV350_REG_SCRATCH_057C:
        return "SCRATCH_057C";
    case RV350_REG_GUI_SCRATCH_0 ... RV350_REG_GUI_SCRATCH_7:
        return "GUI_SCRATCH";
    case RV350_REG_HOST_PATH_CNTL:
        return "HOST_PATH_CNTL";
    case RV350_REG_MEM_CNTL:
        return "MEM_CNTL";
    case RV350_REG_MEM_TIMING_CNTL:
        return "MEM_TIMING_CNTL";
    case RV350_REG_MC_FB_LOCATION:
        return "MC_FB_LOCATION";
    case RV350_REG_MC_AGP_LOCATION:
        return "MC_AGP_LOCATION";
    case RV350_REG_MC_STATUS:
        return "MC_STATUS";
    case RV350_REG_MEM_SDRAM_MODE_REG:
        return "MEM_SDRAM_MODE_REG";
    case RV350_REG_MC_READ_CNTL_AB:
        return "MC_READ_CNTL_AB";
    case RV350_REG_AIC_CNTL:
        return "AIC_CNTL";
    case RV350_REG_AIC_PT_BASE:
        return "AIC_PT_BASE";
    case RV350_REG_AIC_LO_ADDR:
        return "AIC_LO_ADDR";
    case RV350_REG_AIC_HI_ADDR:
        return "AIC_HI_ADDR";
    case RV350_REG_MC_IND_INDEX:
        return "MC_IND_INDEX";
    case RV350_REG_MC_IND_DATA:
        return "MC_IND_DATA";
    case RV350_REG_CRTC_H_TOTAL_DISP:
        return "CRTC_H_TOTAL_DISP";
    case RV350_REG_CRTC_H_SYNC_STRT_WID:
        return "CRTC_H_SYNC_STRT_WID";
    case RV350_REG_CRTC_V_TOTAL_DISP:
        return "CRTC_V_TOTAL_DISP";
    case RV350_REG_CRTC_V_SYNC_STRT_WID:
        return "CRTC_V_SYNC_STRT_WID";
    case RV350_REG_CRTC_VLINE_CRNT_VLINE:
        return "CRTC_VLINE_CRNT_VLINE";
    case RV350_REG_CRTC_CRNT_FRAME:
        return "CRTC_CRNT_FRAME";
    case RV350_REG_CRTC_GUI_TRIG_VLINE:
        return "CRTC_GUI_TRIG_VLINE";
    case RV350_REG_CRTC_OFFSET:
        return "CRTC_OFFSET";
    case RV350_REG_CRTC_OFFSET_CNTL:
        return "CRTC_OFFSET_CNTL";
    case RV350_REG_CRTC_PITCH:
        return "CRTC_PITCH";
    case RV350_REG_DISPLAY_BASE_ADDR:
        return "DISPLAY_BASE_ADDR";
    case RV350_REG_CUR_OFFSET:
        return "CUR_OFFSET";
    case RV350_REG_CUR_HORZ_VERT_POSN:
        return "CUR_HORZ_VERT_POSN";
    case RV350_REG_CUR_HORZ_VERT_OFF:
        return "CUR_HORZ_VERT_OFF";
    case RV350_REG_CUR_CLR0:
        return "CUR_CLR0";
    case RV350_REG_CUR_CLR1:
        return "CUR_CLR1";
    case RV350_REG_CRTC2_H_TOTAL_DISP:
        return "CRTC2_H_TOTAL_DISP";
    case RV350_REG_CRTC2_H_SYNC_STRT_WID:
        return "CRTC2_H_SYNC_STRT_WID";
    case RV350_REG_CRTC2_V_TOTAL_DISP:
        return "CRTC2_V_TOTAL_DISP";
    case RV350_REG_CRTC2_V_SYNC_STRT_WID:
        return "CRTC2_V_SYNC_STRT_WID";
    case RV350_REG_CRTC2_VLINE_CRNT_VLINE:
        return "CRTC2_VLINE_CRNT_VLINE";
    case RV350_REG_CRTC2_CRNT_FRAME:
        return "CRTC2_CRNT_FRAME";
    case RV350_REG_CRTC2_GUI_TRIG_VLINE:
        return "CRTC2_GUI_TRIG_VLINE";
    case RV350_REG_CRTC2_OFFSET:
        return "CRTC2_OFFSET";
    case RV350_REG_CRTC2_OFFSET_CNTL:
        return "CRTC2_OFFSET_CNTL";
    case RV350_REG_CRTC2_PITCH:
        return "CRTC2_PITCH";
    case RV350_REG_CRTC2_GEN_CNTL:
        return "CRTC2_GEN_CNTL";
    case RV350_REG_CRTC2_STATUS:
        return "CRTC2_STATUS";
    case RV350_REG_CP_RB_BASE:
        return "CP_RB_BASE";
    case RV350_REG_CP_RB_CNTL:
        return "CP_RB_CNTL";
    case RV350_REG_CP_RB_RPTR_ADDR:
        return "CP_RB_RPTR_ADDR";
    case RV350_REG_CP_RB_RPTR:
        return "CP_RB_RPTR";
    case RV350_REG_CP_RB_WPTR:
        return "CP_RB_WPTR";
    case RV350_REG_CP_RB_WPTR_DELAY:
        return "CP_RB_WPTR_DELAY";
    case RV350_REG_CP_RB_RPTR_WR:
        return "CP_RB_RPTR_WR";
    case RV350_REG_CP_IB_BASE:
        return "CP_IB_BASE";
    case RV350_REG_CP_IB_BUFSZ:
        return "CP_IB_BUFSZ";
    case RV350_REG_CP_CSQ_CNTL:
        return "CP_CSQ_CNTL";
    case RV350_REG_CP_CSQ_MODE:
        return "CP_CSQ_MODE";
    case RV350_REG_SCRATCH_UMSK:
        return "SCRATCH_UMSK";
    case RV350_REG_SCRATCH_ADDR:
        return "SCRATCH_ADDR";
    case RV350_REG_CP_RESYNC_ADDR:
        return "CP_RESYNC_ADDR";
    case RV350_REG_CP_RESYNC_DATA:
        return "CP_RESYNC_DATA";
    case RV350_REG_RB3D_DSTCACHE_CTLSTAT:
        return "RB3D_DSTCACHE_CTLSTAT";
    case RV350_REG_CP_CSQ_ADDR:
        return "CP_CSQ_ADDR";
    case RV350_REG_CP_CSQ_DATA:
        return "CP_CSQ_DATA";
    case RV350_REG_CP_CSQ_STAT:
        return "CP_CSQ_STAT";
    case RV350_REG_CP_CSQ2_STAT:
        return "CP_CSQ2_STAT";
    case RV350_REG_RBBM_STATUS:
        return "RBBM_STATUS";
    case RV350_REG_IDCT_RB_CONTROL:
        return "IDCT_RB_CONTROL";
    case RV350_REG_IDCT_RB_RPTR:
        return "IDCT_RB_RPTR";
    case RV350_REG_IDCT_RB_WPTR:
        return "IDCT_RB_WPTR";
    case RV350_REG_IDCT_COEF_DATA:
        return "IDCT_COEF_DATA";
    case RV350_REG_IDCT_STATUS:
        return "IDCT_STATUS";
    case RV350_REG_PCI_CONFIG_MIRROR ... \
         RV350_REG_PCI_CONFIG_MIRROR + RV350_REG_PCI_CONFIG_MIRROR_SIZE - 1:
        return "PCI_CONFIG_MIRROR";
    default:
        return "UNKNOWN";
    }
}

static uint64_t rv350_guest_pc(void)
{
    CPUState *cpu = current_cpu;

    if (!cpu || !cpu->cc || !cpu->cc->get_pc) {
        return 0;
    }
    return (uint64_t)cpu->cc->get_pc(cpu);
}

static void rv350_log_access(RV350State *s, bool write, hwaddr addr,
                             uint64_t value, unsigned size)
{
    if (!s->debug) {
        return;
    }

    qemu_log_mask(LOG_UNIMP,
                  "rv350[%" PRId64 "ns]: %s %s addr=0x%04" HWADDR_PRIx
                  " width=%u data=0x%08" PRIx64 " pc=0x%08" PRIx64 "\n",
                  qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),
                  write ? "write" : "read", rv350_reg_name(addr),
                  addr, size, value, rv350_guest_pc());
}

static void rv350_log_unmapped(bool write, hwaddr addr, unsigned size,
                               uint64_t value)
{
    qemu_log_mask(LOG_UNIMP,
                  "rv350[%" PRId64 "ns]: %s UNKNOWN addr=0x%04"
                  HWADDR_PRIx " width=%u data=0x%08" PRIx64
                  " pc=0x%08" PRIx64 "\n",
                  qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),
                  write ? "write" : "read", addr, size, value,
                  rv350_guest_pc());
}

static uint32_t rv350_i2c(bitbang_i2c_interface *i2c, uint32_t data, int base)
{
    bool c = (data & BIT(base + 17)) ? !!(data & BIT(base + 1)) : true;
    bool d = (data & BIT(base + 16)) ? !!(data & BIT(base)) : true;

    bitbang_i2c_set(i2c, BITBANG_I2C_SCL, c);
    d = bitbang_i2c_set(i2c, BITBANG_I2C_SDA, d);

    data &= ~0x300u;
    if (c) {
        data |= BIT(base + 9);
    }
    if (d) {
        data |= BIT(base + 8);
    }
    return data;
}

static void rv350_pll_update(void *opaque)
{
    rv350_pll_apply_pending(opaque);
}

void rv350_pll_init(RV350State *s)
{
    timer_init_ns(&s->pll_update_timer, QEMU_CLOCK_VIRTUAL,
                  rv350_pll_update, s);
}

void rv350_pll_reset(RV350State *s)
{
    timer_del(&s->pll_update_timer);
    s->regs.ppll_update_pending = false;
    s->regs.p2pll_update_pending = false;
    s->regs.ppll_pending_ref_div = 0;
    s->regs.p2pll_pending_ref_div = 0;
    memset(s->regs.ppll_pending_div, 0,
           sizeof(s->regs.ppll_pending_div));
    s->regs.p2pll_pending_div0 = 0;
}

static uint32_t rv350_pll_read_reg(RV350State *s)
{
    unsigned index = s->regs.clock_cntl_index & RV350_CLOCK_CNTL_INDEX_MASK;

    switch (index) {
    case RV350_PLL_PPLL_CNTL:
        return s->regs.ppll_cntl;
    case RV350_PLL_PPLL_REF_DIV:
        return s->regs.ppll_ref_div |
               (s->regs.ppll_update_pending ? RV350_PPLL_ATOMIC_UPDATE_R : 0);
    case RV350_PLL_PPLL_DIV_0:
    case RV350_PLL_PPLL_DIV_1:
    case RV350_PLL_PPLL_DIV_2:
    case RV350_PLL_PPLL_DIV_3:
        return s->regs.ppll_div[index - RV350_PLL_PPLL_DIV_0];
    case RV350_PLL_VCLK_ECP_CNTL:
        return s->regs.vclk_ecp_cntl;
    case RV350_PLL_HTOTAL_CNTL:
        return s->regs.htotal_cntl;
    case RV350_PLL_M_SPLL_REF_FB_DIV:
        return s->regs.m_spll_ref_fb_div;
    case RV350_PLL_SPLL_CNTL:
        return s->regs.spll_cntl;
    case RV350_PLL_SCLK_CNTL:
        return s->regs.sclk_cntl;
    case RV350_PLL_MPLL_CNTL:
        return s->regs.mpll_cntl;
    case RV350_PLL_MCLK_CNTL:
        return s->regs.mclk_cntl;
    case RV350_PLL_PLL_TEST_CNTL:
        return s->regs.pll_test_cntl;
    case RV350_PLL_PLL_PWRMGT_CNTL:
        return s->regs.pll_pwrmgt_cntl;
    case RV350_PLL_SCLK_CNTL2:
        return s->regs.sclk_cntl2;
    case RV350_PLL_P2PLL_CNTL:
        return s->regs.p2pll_cntl;
    case RV350_PLL_P2PLL_REF_DIV:
        return s->regs.p2pll_ref_div |
               (s->regs.p2pll_update_pending ?
                RV350_PPLL_ATOMIC_UPDATE_R : 0);
    case RV350_PLL_P2PLL_DIV_0:
        return s->regs.p2pll_div0;
    case RV350_PLL_PIXCLKS_CNTL:
        return s->regs.pixclks_cntl;
    case RV350_PLL_HTOTAL2_CNTL:
        return s->regs.htotal2_cntl;
    case RV350_PLL_SCLK_MORE_CNTL:
        return s->regs.sclk_more_cntl;
    default:
        qemu_log_mask(LOG_UNIMP,
                      "rv350[%" PRId64 "ns]: PLL read unknown index=0x%02x "
                      "width=4\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), index);
        return 0;
    }
}

static void rv350_pll_stage_ppll(RV350State *s)
{
    if (!(s->regs.ppll_cntl & RV350_PPLL_ATOMIC_UPDATE_EN)) {
        s->regs.ppll_ref_div = s->regs.ppll_pending_ref_div;
        memcpy(s->regs.ppll_div, s->regs.ppll_pending_div,
               sizeof(s->regs.ppll_div));
        s->regs.ppll_update_pending = false;
        rv350_display_notify(s);
        return;
    }

    s->regs.ppll_update_pending = true;
    timer_mod(&s->pll_update_timer,
              qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1000000);
}

static void rv350_pll_stage_p2pll(RV350State *s)
{
    if (!(s->regs.p2pll_cntl & RV350_PPLL_ATOMIC_UPDATE_EN)) {
        s->regs.p2pll_ref_div = s->regs.p2pll_pending_ref_div;
        s->regs.p2pll_div0 = s->regs.p2pll_pending_div0;
        s->regs.p2pll_update_pending = false;
        rv350_display_notify(s);
        return;
    }

    s->regs.p2pll_update_pending = true;
    timer_mod(&s->pll_update_timer,
              qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1000000);
}

static void rv350_pll_write_reg(RV350State *s, uint32_t value)
{
    unsigned index = s->regs.clock_cntl_index & RV350_CLOCK_CNTL_INDEX_MASK;
    uint32_t payload = value & ~RV350_PPLL_ATOMIC_UPDATE_W;

    if (!s->regs.ppll_update_pending) {
        s->regs.ppll_pending_ref_div = s->regs.ppll_ref_div;
        memcpy(s->regs.ppll_pending_div, s->regs.ppll_div,
               sizeof(s->regs.ppll_pending_div));
    }
    if (!s->regs.p2pll_update_pending) {
        s->regs.p2pll_pending_ref_div = s->regs.p2pll_ref_div;
        s->regs.p2pll_pending_div0 = s->regs.p2pll_div0;
    }

    switch (index) {
    case RV350_PLL_PPLL_CNTL:
        s->regs.ppll_cntl = value;
        break;
    case RV350_PLL_PPLL_REF_DIV:
        if ((value & RV350_PPLL_ATOMIC_UPDATE_W) && !payload) {
            /* A write of only the atomic-update bit commits staged values. */
            if (s->regs.ppll_update_pending) {
                timer_mod(&s->pll_update_timer,
                          qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1000000);
            }
            break;
        }
        s->regs.ppll_pending_ref_div = payload;
        rv350_pll_stage_ppll(s);
        break;
    case RV350_PLL_PPLL_DIV_0:
    case RV350_PLL_PPLL_DIV_1:
    case RV350_PLL_PPLL_DIV_2:
    case RV350_PLL_PPLL_DIV_3:
        s->regs.ppll_pending_div[index - RV350_PLL_PPLL_DIV_0] = payload;
        rv350_pll_stage_ppll(s);
        break;
    case RV350_PLL_VCLK_ECP_CNTL:
        s->regs.vclk_ecp_cntl = value;
        rv350_display_notify(s);
        break;
    case RV350_PLL_HTOTAL_CNTL:
        s->regs.htotal_cntl = value;
        break;
    case RV350_PLL_M_SPLL_REF_FB_DIV:
        s->regs.m_spll_ref_fb_div = value;
        break;
    case RV350_PLL_SPLL_CNTL:
        s->regs.spll_cntl = value;
        break;
    case RV350_PLL_SCLK_CNTL:
        s->regs.sclk_cntl = value;
        break;
    case RV350_PLL_MPLL_CNTL:
        s->regs.mpll_cntl = value;
        break;
    case RV350_PLL_MCLK_CNTL:
        s->regs.mclk_cntl = value;
        break;
    case RV350_PLL_PLL_TEST_CNTL:
        s->regs.pll_test_cntl = value;
        break;
    case RV350_PLL_PLL_PWRMGT_CNTL:
        s->regs.pll_pwrmgt_cntl = value;
        break;
    case RV350_PLL_SCLK_CNTL2:
        s->regs.sclk_cntl2 = value;
        break;
    case RV350_PLL_P2PLL_CNTL:
        s->regs.p2pll_cntl = value;
        break;
    case RV350_PLL_P2PLL_REF_DIV:
        if ((value & RV350_PPLL_ATOMIC_UPDATE_W) && !payload) {
            if (s->regs.p2pll_update_pending) {
                timer_mod(&s->pll_update_timer,
                          qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1000000);
            }
            break;
        }
        s->regs.p2pll_pending_ref_div = payload;
        rv350_pll_stage_p2pll(s);
        break;
    case RV350_PLL_P2PLL_DIV_0:
        s->regs.p2pll_pending_div0 = payload;
        rv350_pll_stage_p2pll(s);
        break;
    case RV350_PLL_PIXCLKS_CNTL:
        s->regs.pixclks_cntl = value;
        rv350_display_notify(s);
        break;
    case RV350_PLL_HTOTAL2_CNTL:
        s->regs.htotal2_cntl = value;
        break;
    case RV350_PLL_SCLK_MORE_CNTL:
        s->regs.sclk_more_cntl = value;
        break;
    default:
        qemu_log_mask(LOG_UNIMP,
                      "rv350[%" PRId64 "ns]: PLL write unknown index=0x%02x "
                      "width=4 data=0x%08x\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), index, value);
        break;
    }
}

void rv350_pll_apply_pending(RV350State *s)
{
    bool changed = false;

    if (s->regs.ppll_update_pending) {
        s->regs.ppll_ref_div = s->regs.ppll_pending_ref_div;
        memcpy(s->regs.ppll_div, s->regs.ppll_pending_div,
               sizeof(s->regs.ppll_div));
        s->regs.ppll_update_pending = false;
        changed = true;
    }
    if (s->regs.p2pll_update_pending) {
        s->regs.p2pll_ref_div = s->regs.p2pll_pending_ref_div;
        s->regs.p2pll_div0 = s->regs.p2pll_pending_div0;
        s->regs.p2pll_update_pending = false;
        changed = true;
    }
    if (changed) {
        rv350_display_notify(s);
    }
}

uint64_t rv350_pll_get_pixel_clock(RV350State *s, bool second)
{
    static const unsigned post_divs[8] = { 1, 2, 4, 8, 3, 16, 6, 12 };
    uint32_t ref_div, fb_div, post_code;

    if (second) {
        if ((s->regs.pixclks_cntl & RV350_PIX2CLK_SRC_SEL_MASK) !=
            RV350_PIX2CLK_SRC_SEL_P2PLLCLK) {
            return 0;
        }
        /* P2 uses P2PLL_DIV_0 (radeon_legacy_crtc.c P2PLL path). */
        ref_div = s->regs.p2pll_ref_div & RV350_PPLL_REF_DIV_MASK;
        fb_div = s->regs.p2pll_div0 & RV350_PPLL_FB_DIV_MASK;
        post_code = (s->regs.p2pll_div0 & RV350_PPLL_POST_DIV_MASK) >>
                    RV350_PPLL_POST_DIV_SHIFT;
    } else {
        if ((s->regs.vclk_ecp_cntl & RV350_VCLK_SRC_SEL_MASK) !=
            RV350_VCLK_SRC_SEL_PPLLCLK) {
            return 0;
        }
        /*
         * R300/RV350 use PPLL_REF_DIV_ACC as the real reference divider.
         * Fall back to the legacy low 10 bits for older programming paths.
         */
        ref_div = (s->regs.ppll_ref_div & RV350_PPLL_REF_DIV_ACC_MASK) >>
                  RV350_PPLL_REF_DIV_ACC_SHIFT;
        if (!ref_div) {
            ref_div = s->regs.ppll_ref_div & RV350_PPLL_REF_DIV_MASK;
        }
        /*
         * radeon_legacy_crtc.c programs P1 through PPLL_DIV_3 with
         * CLOCK_CNTL_INDEX.PLL_DIV_SEL = 3.
         */
        fb_div = s->regs.ppll_div[3] & RV350_PPLL_FB_DIV_MASK;
        post_code = (s->regs.ppll_div[3] & RV350_PPLL_POST_DIV_MASK) >>
                    RV350_PPLL_POST_DIV_SHIFT;
    }

    if (!ref_div || !fb_div) {
        return 0;
    }

    return (uint64_t)RV350_PLL_REF_FREQ_HZ * fb_div /
           (ref_div * post_divs[post_code & 7]);
}

void rv350_update_irq(RV350State *s)
{
    bool level;

    /*
     * Radeon GEN_INT_STATUS bits are level-sensitive and only asserted when
     * the corresponding GEN_INT_CNTL bit is enabled.
     */
    level = !!(s->regs.gen_int_cntl & s->regs.gen_int_status);
    if (s->debug) {
        qemu_log_mask(LOG_UNIMP,
                      "rv350[%" PRId64 "ns]: IRQ level=%d "
                      "status=0x%08x cntl=0x%08x\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), level,
                      s->regs.gen_int_status, s->regs.gen_int_cntl);
    }
    pci_set_irq(&s->pci_dev, level);
}

void rv350_signal_gui_idle(RV350State *s)
{
    s->regs.gen_int_status |= RV350_GUI_IDLE_STAT;
    rv350_update_irq(s);
}

static void rv350_dma_start(RV350State *s, uint32_t table)
{
    uint64_t desc_addr = table & ~15u;
    unsigned i;

    for (i = 0; i < RV350_DMA_MAX_DESCRIPTORS; i++, desc_addr += 16) {
        uint32_t desc[4];
        uint32_t src, dst, command, left;

        if (rv350_gpu_read(s, desc_addr, desc, sizeof(desc)) != 0) {
            qemu_log_mask(LOG_GUEST_ERROR, "rv350-dma: descriptor fetch "
                          "failed at 0x%08" PRIx64 "\n", desc_addr);
            return;
        }
        src = le32_to_cpu(desc[0]);
        dst = le32_to_cpu(desc[1]);
        command = le32_to_cpu(desc[2]);
        left = command & RV350_DMA_BYTE_COUNT_MASK;

        if (command & RV350_DMA_MODE_MASK) {
            qemu_log_mask(LOG_UNIMP, "rv350-dma: unsupported mode in command "
                          "0x%08x\n", command);
            return;
        }
        while (left) {
            uint8_t buf[4096];
            uint32_t chunk = MIN(left, sizeof(buf));

            if (rv350_gpu_read(s, src, buf, chunk) != 0 ||
                rv350_gpu_write(s, dst, buf, chunk) != 0) {
                qemu_log_mask(LOG_GUEST_ERROR, "rv350-dma: transfer fault "
                              "src=0x%08x dst=0x%08x\n", src, dst);
                return;
            }
            src += chunk;
            dst += chunk;
            left -= chunk;
        }
        if (command & RV350_DMA_EOL) {
            if (!(command & RV350_DMA_INTDIS)) {
                rv350_signal_gui_idle(s);
            }
            return;
        }
    }
    qemu_log_mask(LOG_GUEST_ERROR, "rv350-dma: unterminated table 0x%08x\n",
                  table);
}

static uint64_t rv350_vram_base(RV350State *s)
{
    pcibus_t bar0 = pci_get_bar_addr(&s->pci_dev, 0);

    return bar0 == PCI_BAR_UNMAPPED ? 0 : (uint64_t)bar0;
}

static uint32_t rv350_reg_read32(RV350State *s, hwaddr addr)
{
    uint32_t offset;
    uint64_t bar0;

    if (rv350_2d_is_reg(addr)) {
        return rv350_2d_read(s, addr);
    }
    if (rv350_3d_is_reg(addr)) {
        return rv350_3d_read(s, addr);
    }

    switch (addr) {
    case RV350_REG_MM_INDEX:
        return s->regs.mm_index;
    case RV350_REG_MM_DATA:
        return s->regs.mm_data;
    case RV350_REG_CLOCK_CNTL_INDEX:
        return s->regs.clock_cntl_index;
    case RV350_REG_CLOCK_CNTL_DATA:
        return rv350_pll_read_reg(s);
    case RV350_REG_BIOS_0_SCRATCH ... RV350_REG_BIOS_7_SCRATCH:
        return s->regs.bios_scratch[(addr - RV350_REG_BIOS_0_SCRATCH) / 4];
    case RV350_REG_GEN_INT_CNTL:
        return s->regs.gen_int_cntl;
    case RV350_REG_GEN_INT_STATUS:
        return s->regs.gen_int_status;
    case RV350_REG_CONFIG_CNTL:
        return s->regs.config_cntl;
    case RV350_REG_CONFIG_XSTRAP:
        return s->regs.config_xstrap;
    case RV350_REG_CONFIG_BONDS:
        return s->regs.config_bonds;
    case RV350_REG_RBBM_SOFT_RESET:
        return s->regs.rbbm_soft_reset;
    case RV350_REG_CONFIG_MEMSIZE:
        /* Read by r100_vram_init_sizes() to determine real VRAM. */
        return s->vga.vram_size;
    case RV350_REG_CONFIG_APER_0_BASE:
        if (s->regs.config_aper_0_base) {
            return s->regs.config_aper_0_base;
        }
        bar0 = rv350_vram_base(s);
        return bar0 ? (uint32_t)bar0 : 0;
    case RV350_REG_CONFIG_APER_1_BASE:
        return s->regs.config_aper_1_base;
    case RV350_REG_CONFIG_APER_SIZE:
        return s->regs.config_aper_size;
    case RV350_REG_CONFIG_REG_1_BASE:
        return s->regs.config_reg_1_base;
    case RV350_REG_CONFIG_REG_APER_SIZE:
        return s->regs.config_reg_aper_size;
    case RV350_REG_SCRATCH_01EC:
        return s->regs.scratch_01ec;
    case RV350_REG_SCRATCH_057C:
        return s->regs.scratch_057c;
    case RV350_REG_GUI_SCRATCH_0 ... RV350_REG_GUI_SCRATCH_7:
        return s->regs.gui_scratch[
            (addr - RV350_REG_GUI_SCRATCH_0) / 4];
    case RV350_REG_SCRATCH_UMSK:
        return s->regs.scratch_umsk;
    case RV350_REG_SCRATCH_ADDR:
        return s->regs.scratch_addr;
    case RV350_REG_CP_RESYNC_ADDR:
        return s->regs.cp_resync_addr;
    case RV350_REG_CP_RESYNC_DATA:
        return s->regs.cp_resync_data;
    case RV350_REG_RB3D_DSTCACHE_CTLSTAT:
        return 0; /* No outstanding writes in the synchronous renderer. */
    case RV350_REG_SURFACE_CNTL:
        return s->regs.surface_cntl;
    case RV350_REG_SURFACE0_LOWER_BOUND ... RV350_REG_SURFACE_LAST: {
        uint32_t *reg = rv350_surface_reg(s, addr);

        return reg ? *reg : 0;
    }
    case RV350_REG_HOST_PATH_CNTL:
        return s->regs.host_path_cntl;
    case RV350_REG_MEM_CNTL:
        return s->regs.mem_cntl;
    case RV350_REG_MEM_TIMING_CNTL:
        return s->regs.mem_timing_cntl;
    case RV350_REG_MC_FB_LOCATION:
        if (s->regs.mc_fb_location) {
            return s->regs.mc_fb_location;
        }
        /*
         * BIOS normally programs this in 64 KiB units.  If it has not been
         * written yet, derive a consistent value from BAR0 and VRAM size.
         */
        bar0 = rv350_vram_base(s);
        if (bar0) {
            uint32_t start = (bar0 >> 16) & 0xffff;
            uint32_t top = ((bar0 + s->vga.vram_size - 1) >> 16) & 0xffff;
            return start | (top << 16);
        }
        return 0;
    case RV350_REG_MC_AGP_LOCATION:
        return s->regs.mc_agp_location;
    case RV350_REG_MC_STATUS:
        /*
         * The RV350 VBIOS polls MC_STATUS[1:0] for 3 after programming the
         * memory controller.  Linux also polls bit 4; ati2mtag polls bit 2
         * or bits 3:2.  Keep all observed ready/idle consumers satisfied.
         */
        return RV350_MC_STATUS_IDLE | RV350_MC_STATUS_IDLE_DRIVER_MASK |
               (s->mc_ready ? RV350_MC_STATUS_READY : 0);
    case RV350_REG_MEM_SDRAM_MODE_REG:
        return s->regs.mem_sdram_mode_reg;
    case RV350_REG_MC_READ_CNTL_AB:
        return s->regs.mc_read_cntl_ab;
    case RV350_REG_AIC_CNTL:
        return s->regs.aic_cntl;
    case RV350_REG_AIC_PT_BASE:
        return s->regs.aic_pt_base;
    case RV350_REG_AIC_LO_ADDR:
        return s->regs.aic_lo_addr;
    case RV350_REG_AIC_HI_ADDR:
        return s->regs.aic_hi_addr;
    case RV350_REG_MC_IND_INDEX:
        return s->regs.mc_ind_index;
    case RV350_REG_MC_IND_DATA:
        return s->regs.mc_ind_regs[s->regs.mc_ind_index &
                                   RV350_MC_IND_ADDR_MASK];
    case RV350_REG_CRTC_GEN_CNTL:
        return s->regs.crtc_gen_cntl;
    case RV350_REG_CRTC_EXT_CNTL:
        return s->regs.crtc_ext_cntl;
    case RV350_REG_DAC_CNTL:
        return s->regs.dac_cntl;
    case RV350_REG_CRTC_STATUS:
        return (s->regs.crtc_status & ~RV350_CRTC_VBLANK_CUR) |
            (rv350_display_in_vblank(s, false) ? RV350_CRTC_VBLANK_CUR : 0);
    case RV350_REG_GPIO_VGA_DDC:
        return s->regs.gpio_vga_ddc;
    case RV350_REG_GPIO_DVI_DDC:
        return s->regs.gpio_dvi_ddc;
    case RV350_REG_GPIO_MONID:
        return s->regs.gpio_monid;
    case RV350_REG_PALETTE_INDEX:
        return (vga_ioport_read(&s->vga, VGA_PEL_IR) << 16) |
               (vga_ioport_read(&s->vga, VGA_PEL_IW) & 0xff);
    case RV350_REG_PALETTE_DATA:
        return vga_ioport_read(&s->vga, VGA_PEL_D);
    case RV350_REG_PALETTE_30_DATA:
        rv350_log_unmapped(false, addr, 4, 0);
        return 0;
    case RV350_REG_CRTC_H_TOTAL_DISP:
        return s->regs.crtc_h_total_disp;
    case RV350_REG_CRTC_H_SYNC_STRT_WID:
        return s->regs.crtc_h_sync_strt_wid;
    case RV350_REG_CRTC_V_TOTAL_DISP:
        return s->regs.crtc_v_total_disp;
    case RV350_REG_CRTC_V_SYNC_STRT_WID:
        return s->regs.crtc_v_sync_strt_wid;
    case RV350_REG_CRTC_VLINE_CRNT_VLINE:
        return rv350_display_scanline(s, false) << 16;
    case RV350_REG_CRTC_CRNT_FRAME:
        return rv350_display_frame(s, false);
    case RV350_REG_CRTC_GUI_TRIG_VLINE:
        return 0;
    case RV350_REG_CRTC_OFFSET:
        return s->regs.crtc_offset;
    case RV350_REG_CRTC_OFFSET_CNTL:
        return s->regs.crtc_offset_cntl;
    case RV350_REG_CRTC_PITCH:
        return s->regs.crtc_pitch;
    case RV350_REG_CRTC_TILE_X0_Y0:
        return s->regs.crtc_tile_x0_y0;
    case RV350_REG_DISPLAY_BASE_ADDR:
        if (s->regs.display_base_addr) {
            return s->regs.display_base_addr;
        }
        bar0 = rv350_vram_base(s);
        return bar0 ? (uint32_t)bar0 : 0;
    case RV350_REG_CUR_OFFSET:
        return s->regs.cur_offset;
    case RV350_REG_CUR_HORZ_VERT_POSN:
        return s->regs.cur_hv_pos;
    case RV350_REG_CUR_HORZ_VERT_OFF:
        return s->regs.cur_hv_off;
    case RV350_REG_CUR_CLR0:
        return s->regs.cur_clr0;
    case RV350_REG_CUR_CLR1:
        return s->regs.cur_clr1;
    case RV350_REG_CRTC2_GEN_CNTL:
        return s->regs.crtc2_gen_cntl;
    case RV350_REG_CRTC2_STATUS:
        return (s->regs.crtc2_status & ~RV350_CRTC2_VBLANK_CUR) |
            (rv350_display_in_vblank(s, true) ? RV350_CRTC2_VBLANK_CUR : 0);
    case RV350_REG_CRTC2_H_TOTAL_DISP:
        return s->regs.crtc2_h_total_disp;
    case RV350_REG_CRTC2_H_SYNC_STRT_WID:
        return s->regs.crtc2_h_sync_strt_wid;
    case RV350_REG_CRTC2_V_TOTAL_DISP:
        return s->regs.crtc2_v_total_disp;
    case RV350_REG_CRTC2_V_SYNC_STRT_WID:
        return s->regs.crtc2_v_sync_strt_wid;
    case RV350_REG_CRTC2_VLINE_CRNT_VLINE:
        return rv350_display_scanline(s, true) << 16;
    case RV350_REG_CRTC2_CRNT_FRAME:
        return rv350_display_frame(s, true);
    case RV350_REG_CRTC2_GUI_TRIG_VLINE:
        return 0;
    case RV350_REG_CRTC2_OFFSET:
        return s->regs.crtc2_offset;
    case RV350_REG_CRTC2_OFFSET_CNTL:
        return s->regs.crtc2_offset_cntl;
    case RV350_REG_CRTC2_PITCH:
        return s->regs.crtc2_pitch;
    case RV350_REG_CRTC2_TILE_X0_Y0:
        return s->regs.crtc2_tile_x0_y0;
    case RV350_REG_CP_RB_BASE:
        return s->regs.cp_rb_base;
    case RV350_REG_CP_RB_CNTL:
        return s->regs.cp_rb_cntl;
    case RV350_REG_CP_RB_RPTR_ADDR:
        return s->regs.cp_rb_rptr_addr;
    case RV350_REG_CP_RB_RPTR:
        return s->regs.cp_rb_rptr;
    case RV350_REG_CP_RB_WPTR:
        return s->regs.cp_rb_wptr;
    case RV350_REG_CP_RB_WPTR_DELAY:
        return s->regs.cp_rb_wptr_delay;
    case RV350_REG_CP_RB_RPTR_WR:
        return s->regs.cp_rb_rptr_wr;
    case RV350_REG_CP_IB_BASE:
        return s->regs.cp_ib_base;
    case RV350_REG_CP_IB_BUFSZ:
        return s->regs.cp_ib_bufsz;
    case RV350_REG_CP_CSQ_CNTL:
        return s->regs.cp_csq_cntl;
    case RV350_REG_CP_CSQ_MODE:
        return s->regs.cp_csq_mode;
    case RV350_REG_CP_CSQ_ADDR:
        return s->regs.cp_csq_addr;
    case RV350_REG_CP_CSQ_DATA:
        return s->regs.cp_csq_data;
    case RV350_REG_CP_CSQ_STAT:
        return s->regs.cp_csq_stat;
    case RV350_REG_CP_CSQ2_STAT:
        return s->regs.cp_csq2_stat;
    case RV350_REG_RBBM_STATUS:
        /*
         * The GUI is idle after every synchronous command, so report a full
         * set of free FIFO entries.  r100_gui_wait_for_idle() first waits for
         * 64 free entries before checking RBBM_ACTIVE.
         */
        return RV350_RBBM_IDLE_FIFO;

    case RV350_REG_DMA_GUI_STATUS:
        return 2;

    case RV350_REG_DMA_VID_STATUS:
        return 8;

    case RV350_REG_IDCT_RB_CONTROL:
        return s->regs.idct_rb_control;
    case RV350_REG_IDCT_RB_RPTR:
        return s->regs.idct_rb_rptr;
    case RV350_REG_IDCT_RB_WPTR:
        return s->regs.idct_rb_wptr;
    case RV350_REG_IDCT_STATUS:
        /*
         * rv350d.h: mmIDCT_STATUS = 0x7ed (dword index).
         * rv350mask.h: IDCT_STATUS__IDCT_IDLE = bit 31.
         * An unused engine is idle, even when its queue is disabled.  Do not
         * claim PIO readiness or completion of work we cannot execute.
         */
        return !s->regs.idct_work_pending ? RV350_IDCT_IDLE : 0;

    default:
        break;
    }

    if (addr >= RV350_REG_PCI_CONFIG_MIRROR &&
        addr < RV350_REG_PCI_CONFIG_MIRROR + RV350_REG_PCI_CONFIG_MIRROR_SIZE) {
        offset = addr - RV350_REG_PCI_CONFIG_MIRROR;
        if (offset + sizeof(uint32_t) <= PCI_CONFIG_SPACE_SIZE) {
            return ldl_le_p(s->pci_dev.config + offset);
        }
        return 0;
    }

    rv350_log_unmapped(false, addr, 4, 0);
    return 0;
}

static void rv350_reg_write32(RV350State *s, hwaddr addr, uint32_t value)
{
    if (rv350_3d_is_reg(addr)) {
        rv350_3d_write(s, addr, value);
        return;
    }

    switch (addr) {
    case RV350_REG_MM_INDEX:
        s->regs.mm_index = value;
        break;
    case RV350_REG_MM_DATA:
        s->regs.mm_data = value;
        break;
    case RV350_REG_CLOCK_CNTL_INDEX:
        s->regs.clock_cntl_index = value;
        break;
    case RV350_REG_CLOCK_CNTL_DATA:
        s->regs.clock_cntl_data = value;
        if (s->regs.clock_cntl_index & RV350_PLL_WR_EN) {
            rv350_pll_write_reg(s, value);
        }
        break;
    case RV350_REG_BIOS_0_SCRATCH ... RV350_REG_BIOS_7_SCRATCH:
        s->regs.bios_scratch[(addr - RV350_REG_BIOS_0_SCRATCH) / 4] = value;
        break;
    case RV350_REG_GEN_INT_CNTL:
        s->regs.gen_int_cntl = value;
        rv350_update_irq(s);
        break;
    case RV350_REG_GEN_INT_STATUS:
        /* Radeon GEN_INT_STATUS is write-one-to-clear. */
        s->regs.gen_int_status &= ~value;
        rv350_update_irq(s);
        break;
    case RV350_REG_CONFIG_CNTL:
        s->regs.config_cntl = value;
        break;
    case RV350_REG_CONFIG_XSTRAP:
        s->regs.config_xstrap = value;
        break;
    case RV350_REG_CONFIG_BONDS:
        s->regs.config_bonds = value;
        break;
    case RV350_REG_RBBM_SOFT_RESET:
        if (value & RV350_SOFT_RESET_CP) {
            s->cp.resync_pending = false;
        }
        if (value & RV350_SOFT_RESET_IDCT) {
            s->regs.idct_rb_control = 0;
            s->regs.idct_rb_rptr = 0;
            s->regs.idct_rb_wptr = 0;
            s->regs.idct_work_pending = false;
        }
        s->regs.rbbm_soft_reset = value;
        break;
    case RV350_REG_CONFIG_APER_0_BASE:
        s->regs.config_aper_0_base = value;
        break;
    case RV350_REG_CONFIG_APER_1_BASE:
        s->regs.config_aper_1_base = value;
        break;
    case RV350_REG_CONFIG_REG_1_BASE:
        s->regs.config_reg_1_base = value;
        break;
    case RV350_REG_CONFIG_REG_APER_SIZE:
        s->regs.config_reg_aper_size = value;
        break;
    case RV350_REG_SCRATCH_01EC:
        s->regs.scratch_01ec = value;
        break;
    case RV350_REG_SCRATCH_057C:
        s->regs.scratch_057c = value;
        break;
    case RV350_REG_GUI_SCRATCH_0 ... RV350_REG_GUI_SCRATCH_7:
        rv350_scratch_write(s, (addr - RV350_REG_GUI_SCRATCH_0) / 4, value);
        break;
    case RV350_REG_DMA_GUI_TABLE_ADDR:
    case RV350_REG_DMA_VID_TABLE_ADDR:
        rv350_dma_start(s, value);
        break;
    case RV350_REG_SCRATCH_UMSK:
        s->regs.scratch_umsk = value;
        break;
    case RV350_REG_SCRATCH_ADDR:
        s->regs.scratch_addr = value & ~31u;
        break;
    case RV350_REG_CP_RESYNC_ADDR:
        s->regs.cp_resync_addr = value;
        break;
    case RV350_REG_CP_RESYNC_DATA:
        rv350_resync_arm(s, value);
        break;
    case RV350_REG_RB3D_DSTCACHE_CTLSTAT:
        if ((value & RV350_RB3D_DC_FINISH) && s->cp.resync_pending) {
            s->cp.resync_pending = false;
            rv350_scratch_write(s, s->cp.resync_index, s->regs.cp_resync_data);
        }
        break;
    case RV350_REG_SURFACE_CNTL:
        s->regs.surface_cntl = value;
        rv350_surface_update(s);
        break;
    case RV350_REG_SURFACE0_LOWER_BOUND ... RV350_REG_SURFACE_LAST: {
        uint32_t *reg = rv350_surface_reg(s, addr);

        if (reg) {
            *reg = value;
            rv350_surface_update(s);
        }
        break;
    }
    case RV350_REG_HOST_PATH_CNTL:
        s->regs.host_path_cntl = value;
        break;
    case RV350_REG_MEM_CNTL:
        s->regs.mem_cntl = value;
        break;
    case RV350_REG_MEM_TIMING_CNTL:
        s->regs.mem_timing_cntl = value;
        break;
    case RV350_REG_MC_FB_LOCATION:
        s->regs.mc_fb_location = value;
        break;
    case RV350_REG_MC_AGP_LOCATION:
        s->regs.mc_agp_location = value;
        break;
    case RV350_REG_MEM_SDRAM_MODE_REG:
        s->regs.mem_sdram_mode_reg = value;
        s->mc_ready = true;
        break;
    case RV350_REG_MC_READ_CNTL_AB:
        s->regs.mc_read_cntl_ab = value;
        break;
    case RV350_REG_AIC_CNTL:
        s->regs.aic_cntl = value;
        rv350_gart_update(s);
        break;
    case RV350_REG_AIC_PT_BASE:
        s->regs.aic_pt_base = value;
        rv350_gart_update(s);
        break;
    case RV350_REG_AIC_LO_ADDR:
        s->regs.aic_lo_addr = value;
        rv350_gart_update(s);
        break;
    case RV350_REG_AIC_HI_ADDR:
        s->regs.aic_hi_addr = value;
        rv350_gart_update(s);
        break;
    case RV350_REG_MC_IND_INDEX:
        s->regs.mc_ind_index = value &
                               (RV350_MC_IND_ADDR_MASK | RV350_MC_IND_WR_EN);
        break;
    case RV350_REG_MC_IND_DATA:
        if (s->regs.mc_ind_index & RV350_MC_IND_WR_EN) {
            s->regs.mc_ind_regs[s->regs.mc_ind_index &
                               RV350_MC_IND_ADDR_MASK] = value;
        } else {
                qemu_log_mask(LOG_GUEST_ERROR,
                          "rv350[%" PRId64 "ns]: MC_IND_DATA write without "
                          "WR_EN width=4 data=0x%08x\n",
                          qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), value);
        }
        break;
    case RV350_REG_CRTC_GEN_CNTL:
        s->regs.crtc_gen_cntl = value;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC_EXT_CNTL:
        s->regs.crtc_ext_cntl = value;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_DAC_CNTL:
        s->regs.dac_cntl = value & 0xffffe3ff;
        s->vga.dac_8bit = !!(value & RV350_DAC_8BIT_EN);
        break;
    case RV350_REG_GPIO_VGA_DDC:
        s->regs.gpio_vga_ddc = rv350_i2c(&s->bbi2c, value, 0);
        break;
    case RV350_REG_GPIO_DVI_DDC:
        s->regs.gpio_dvi_ddc = rv350_i2c(&s->bbi2c, value, 0);
        break;
    case RV350_REG_GPIO_MONID:
        s->regs.gpio_monid = rv350_i2c(&s->bbi2c, value, 0);
        break;
    case RV350_REG_PALETTE_INDEX:
        vga_ioport_write(&s->vga, VGA_PEL_IW, value & 0xff);
        break;
    case RV350_REG_PALETTE_DATA:
        value = bswap32(value) >> 8;
        vga_ioport_write(&s->vga, VGA_PEL_D, value & 0xff);
        value >>= 8;
        vga_ioport_write(&s->vga, VGA_PEL_D, value & 0xff);
        value >>= 8;
        vga_ioport_write(&s->vga, VGA_PEL_D, value & 0xff);
        rv350_display_notify(s);
        break;
    case RV350_REG_PALETTE_30_DATA:
        qemu_log_mask(LOG_UNIMP,
                      "rv350[%" PRId64 "ns]: PALETTE_30_DATA write width=4 "
                      "data=0x%08x\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), value);
        break;
    case RV350_REG_CRTC_STATUS:
        s->regs.crtc_status &= ~(value & (1u << 1));
        break;
    case RV350_REG_CRTC_H_TOTAL_DISP:
        s->regs.crtc_h_total_disp = value & 0x01ff03ff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC_H_SYNC_STRT_WID:
        s->regs.crtc_h_sync_strt_wid = value & 0x00ff1fff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC_V_TOTAL_DISP:
        s->regs.crtc_v_total_disp = value & 0x07ff07ff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC_V_SYNC_STRT_WID:
        s->regs.crtc_v_sync_strt_wid = value & 0x00ff0fff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC_OFFSET:
        s->regs.crtc_offset = value & 0x07ffffff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC_OFFSET_CNTL:
        s->regs.crtc_offset_cntl = value;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC_PITCH:
        s->regs.crtc_pitch = value & 0x07ff07ff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC_TILE_X0_Y0:
        s->regs.crtc_tile_x0_y0 = value;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_DISPLAY_BASE_ADDR:
        s->regs.display_base_addr = value;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CUR_OFFSET:
        s->regs.cur_offset = value & 0x07ffffff;
        rv350_display_notify(s);
        break;
    case RV350_REG_CUR_HORZ_VERT_POSN:
        s->regs.cur_hv_pos = value & 0x3fff3fff;
        rv350_display_notify(s);
        break;
    case RV350_REG_CUR_HORZ_VERT_OFF:
        s->regs.cur_hv_off = value & 0x3fff3fff;
        rv350_display_notify(s);
        break;
    case RV350_REG_CUR_CLR0:
        s->regs.cur_clr0 = value & 0x00ffffff;
        rv350_display_notify(s);
        break;
    case RV350_REG_CUR_CLR1:
        s->regs.cur_clr1 = value & 0x00ffffff;
        rv350_display_notify(s);
        break;
    case RV350_REG_CRTC2_GEN_CNTL:
        s->regs.crtc2_gen_cntl = value;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC2_STATUS:
        s->regs.crtc2_status &= ~(value & (1u << 1));
        break;
    case RV350_REG_CRTC2_H_TOTAL_DISP:
        s->regs.crtc2_h_total_disp = value & 0x01ff03ff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC2_H_SYNC_STRT_WID:
        s->regs.crtc2_h_sync_strt_wid = value & 0x00ff1fff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC2_V_TOTAL_DISP:
        s->regs.crtc2_v_total_disp = value & 0x07ff07ff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC2_V_SYNC_STRT_WID:
        s->regs.crtc2_v_sync_strt_wid = value & 0x00ff0fff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC2_OFFSET:
        s->regs.crtc2_offset = value & 0x07ffffff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC2_OFFSET_CNTL:
        s->regs.crtc2_offset_cntl = value;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC2_PITCH:
        s->regs.crtc2_pitch = value & 0x07ff07ff;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CRTC2_TILE_X0_Y0:
        s->regs.crtc2_tile_x0_y0 = value;
        rv350_display_rv350_mode_write(s);
        break;
    case RV350_REG_CP_RB_BASE:
        s->regs.cp_rb_base = value;
        break;
    case RV350_REG_CP_RB_CNTL:
        s->regs.cp_rb_cntl = value;
        break;
    case RV350_REG_CP_RB_RPTR_ADDR:
        s->regs.cp_rb_rptr_addr = value;
        break;
    case RV350_REG_CP_RB_RPTR:
        s->regs.cp_rb_rptr = value;
        break;
    case RV350_REG_CP_RB_WPTR:
        s->regs.cp_rb_wptr = value;
        if (!s->cp.executing) {
            rv350_cp_wptr_write(s);
        }
        break;
    case RV350_REG_CP_RB_WPTR_DELAY:
        s->regs.cp_rb_wptr_delay = value;
        break;
    case RV350_REG_CP_RB_RPTR_WR:
        s->regs.cp_rb_rptr_wr = value;
        s->regs.cp_rb_rptr = value;
        break;
    case RV350_REG_CP_IB_BASE:
        s->regs.cp_ib_base = value;
        break;
    case RV350_REG_CP_IB_BUFSZ:
        s->regs.cp_ib_bufsz = value;
        rv350_cp_ib_write(s);
        break;
    case RV350_REG_CP_CSQ_CNTL:
        s->regs.cp_csq_cntl = value;
        break;
    case RV350_REG_CP_CSQ_MODE:
        s->regs.cp_csq_mode = value;
        break;
    case RV350_REG_CP_CSQ_ADDR:
        s->regs.cp_csq_addr = value;
        break;
    case RV350_REG_CP_CSQ_DATA:
        s->regs.cp_csq_data = value;
        break;
    case RV350_REG_CP_CSQ_STAT:
        s->regs.cp_csq_stat = value;
        break;
    case RV350_REG_CP_CSQ2_STAT:
        s->regs.cp_csq2_stat = value;
        break;
    case RV350_REG_IDCT_RB_CONTROL:
        s->regs.idct_rb_control = value;
        break;
    case RV350_REG_IDCT_RB_RPTR:
        if (s->regs.idct_rb_control & RV350_IDCT_RB_RPTR_WR_ENA) {
            s->regs.idct_rb_rptr = value & RV350_IDCT_RB_PTR_MASK;
        }
        break;
    case RV350_REG_IDCT_RB_WPTR:
        s->regs.idct_rb_wptr = value & RV350_IDCT_RB_PTR_MASK;
        if (s->regs.idct_rb_wptr != s->regs.idct_rb_rptr) {
            s->regs.idct_work_pending = true;
            qemu_log_mask(LOG_UNIMP, "rv350: IDCT ring execution unsupported\n");
        }
        break;
    case RV350_REG_IDCT_COEF_DATA:
        s->regs.idct_work_pending = true;
        qemu_log_mask(LOG_UNIMP, "rv350: IDCT coefficient input unsupported\n");
        break;
    case RV350_REG_CONFIG_MEMSIZE:
    case RV350_REG_CONFIG_APER_SIZE:
    case RV350_REG_MC_STATUS:
    case RV350_REG_RBBM_STATUS:
    case RV350_REG_IDCT_STATUS:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "rv350[%" PRId64 "ns]: write read-only %s addr=0x%04"
                      HWADDR_PRIx " width=4 data=0x%08x\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),
                      rv350_reg_name(addr), addr, value);
        break;
    default:
        if (addr >= RV350_REG_PCI_CONFIG_MIRROR &&
            addr < RV350_REG_PCI_CONFIG_MIRROR +
                   RV350_REG_PCI_CONFIG_MIRROR_SIZE) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "rv350: write to PCI config mirror at 0x%04"
                          HWADDR_PRIx "\n", addr);
            break;
        }
        rv350_log_unmapped(true, addr, 4, value);
        break;
    }
}

static bool rv350_mm_data_target(RV350State *s, hwaddr addr, unsigned size,
                                 bool *vram, hwaddr *target)
{
    uint64_t offset;
    uint32_t index = s->regs.mm_index;

    offset = (uint64_t)(index & 0x7fffffffu) + (addr - RV350_REG_MM_DATA);
    *vram = !!(index & 0x80000000u);
    *target = (hwaddr)offset;

    if (*vram) {
        return offset <= s->vga.vram_size &&
               size <= s->vga.vram_size - offset;
    }

    /*
     * Do not allow MM_DATA to alias MM_INDEX/MM_DATA.  Apart from being
     * meaningless, this would recurse forever.
     */
    return (index & 0x7fffffffu) > RV350_REG_MM_DATA + 3 &&
           offset + size <= RV350_MMIO_SIZE;
}

static uint64_t rv350_mm_data_read(RV350State *s, hwaddr addr, unsigned size)
{
    bool vram;
    hwaddr target;
    uint8_t *ptr;
    uint64_t value;

    if (!rv350_mm_data_target(s, addr, size, &vram, &target)) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "rv350[%" PRId64 "ns]: MM_DATA read with bad "
                      "MM_INDEX=0x%08x addr=0x%04" HWADDR_PRIx
                      " width=%u\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), s->regs.mm_index,
                      addr, size);
        return 0;
    }

    if (!vram) {
        return rv350_mmio_read(s, target, size);
    }

    target = rv350_surface_translate(s, target);
    ptr = s->vga.vram_ptr + target;
    switch (size) {
    case 1:
        value = ldub_p(ptr);
        break;
    case 2:
        value = lduw_le_p(ptr);
        break;
    case 4:
        value = ldl_le_p(ptr);
        break;
    default:
        value = 0;
        break;
    }
    return value;
}

static void rv350_gen_int_status_write(RV350State *s, hwaddr addr,
                                       uint64_t value, unsigned size)
{
    unsigned shift = (addr & 3) * 8;
    uint32_t mask = size >= 4 ? 0xffffffffu : ((1u << (size * 8)) - 1u);
    uint32_t bits = ((uint32_t)value & mask) << shift;

    /* W1C must only clear bits in bytes that were actually written. */
    s->regs.gen_int_status &= ~bits;
    rv350_update_irq(s);
}

static void rv350_mm_data_write(RV350State *s, hwaddr addr, uint64_t value,
                                unsigned size)
{
    bool vram;
    hwaddr target;
    uint8_t *ptr;

    if (!rv350_mm_data_target(s, addr, size, &vram, &target)) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "rv350[%" PRId64 "ns]: MM_DATA write with bad "
                      "MM_INDEX=0x%08x addr=0x%04" HWADDR_PRIx
                      " width=%u data=0x%08" PRIx64 "\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), s->regs.mm_index,
                      addr, size, value);
        return;
    }

    if (!vram) {
        rv350_mmio_write(s, target, value, size);
        return;
    }

    target = rv350_surface_translate(s, target);
    ptr = s->vga.vram_ptr + target;
    switch (size) {
    case 1:
        stb_p(ptr, value);
        break;
    case 2:
        stw_le_p(ptr, value);
        break;
    case 4:
        stl_le_p(ptr, value);
        break;
    default:
        return;
    }
    memory_region_set_dirty(&s->vga.vram, target, size);
}

uint64_t rv350_mmio_read(void *opaque, hwaddr addr, unsigned size)
{
    RV350State *s = opaque;
    uint64_t value = 0;
    unsigned i;

    if (addr >= RV350_REG_MM_DATA && addr < RV350_REG_MM_DATA + 4) {
        return rv350_mm_data_read(s, addr, size);
    }

    if (size == 4 && !(addr & 3)) {
        value = rv350_reg_read32(s, addr);
        rv350_log_access(s, false, addr, value, size);
        return value;
    }

    /*
     * The Radeon register file is 32-bit.  Assemble byte/word accesses from
     * the containing dword so a guest byte write cannot bypass a register's
     * side effects.
     */
    for (i = 0; i < size; i++) {
        hwaddr byte_addr = addr + i;
        uint32_t word = rv350_reg_read32(s, byte_addr & ~(hwaddr)3);
        value |= (uint64_t)((word >> ((byte_addr & 3) * 8)) & 0xff) << (i * 8);
    }

    rv350_log_access(s, false, addr, value, size);
    return value;
}

void rv350_mmio_write(void *opaque, hwaddr addr, uint64_t value,
                      unsigned size)
{
    RV350State *s = opaque;
    unsigned i;

    rv350_log_access(s, true, addr, value, size);

    if (addr >= RV350_REG_MM_DATA && addr < RV350_REG_MM_DATA + 4) {
        rv350_mm_data_write(s, addr, value, size);
        return;
    }

    if (addr >= RV350_REG_GEN_INT_STATUS &&
        addr < RV350_REG_GEN_INT_STATUS + 4) {
        rv350_gen_int_status_write(s, addr, value, size);
        return;
    }

    if (rv350_2d_is_reg(addr & ~(hwaddr)3)) {
        rv350_2d_write(s, addr, value, size);
        return;
    }

    if (size == 4 && !(addr & 3)) {
        rv350_reg_write32(s, addr, value);
        return;
    }

    /*
     * The palette registers are byte-stream interfaces.  Do not merge byte
     * writes into one 32-bit PALETTE_DATA write: each byte is a color
     * component and the DAC index advances per component.
     */
    if (addr >= RV350_REG_PALETTE_INDEX &&
        addr < RV350_REG_PALETTE_30_DATA + 4) {
        for (i = 0; i < size; i++) {
            hwaddr byte_addr = addr + i;
            uint8_t byte = (value >> (i * 8)) & 0xff;

            if (byte_addr == RV350_REG_PALETTE_INDEX) {
                vga_ioport_write(&s->vga, VGA_PEL_IW, byte);
            } else if (byte_addr >= RV350_REG_PALETTE_DATA &&
                       byte_addr < RV350_REG_PALETTE_DATA + 4) {
                vga_ioport_write(&s->vga, VGA_PEL_D, byte);
            }
        }
        rv350_display_notify(s);
        return;
    }

    for (i = 0; i < size; i++) {
        hwaddr byte_addr = addr + i;
        hwaddr word_addr = byte_addr & ~(hwaddr)3;
        unsigned shift = (byte_addr & 3) * 8;
        uint32_t word = rv350_reg_read32(s, word_addr);
        uint32_t byte = (value >> (i * 8)) & 0xff;

        word = (word & ~(0xffu << shift)) | (byte << shift);
        rv350_reg_write32(s, word_addr, word);
    }
}

void rv350_regs_reset(RV350State *s)
{
    memset(&s->regs, 0, sizeof(s->regs));
    s->mc_ready = false;

    /*
     * RV350 has a 128-bit memory path.  r300_mc_init() decodes this from
     * R300_MEM_NUM_CHANNELS_MASK (radeon_reg.h / r300.c).
     */
    s->regs.mem_cntl = RV350_MEM_CNTL_128BIT;

    /*
     * The BIOS normally programs the aperture size before the OS driver runs.
     * With no VBIOS image, expose the full BAR0 size and the generation-2
     * HDP aperture bit so Linux's accessible-VRAM calculation is bounded by
     * BAR0 rather than by a larger invented value.
     */
    if (s->vga.vram_size) {
        s->regs.config_aper_size = s->vga.vram_size;
    }
    s->regs.host_path_cntl = RV350_HDP_APER_CNTL;

    s->regs.gen_int_cntl = 0;
    s->regs.gen_int_status = 0;
    rv350_memory_reset(s);
    rv350_2d_reset(s);
    rv350_cp_reset(s);
    rv350_3d_reset(s);
}

const MemoryRegionOps rv350_mmio_ops = {
    .read = rv350_mmio_read,
    .write = rv350_mmio_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};
