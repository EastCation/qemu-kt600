/*
 * QEMU emulation of the ATI RV350 (Radeon 9600 Pro)
 *
 * This is a local research device model.  It is intentionally split from the
 * existing ati-vga device, which models Rage 128 / RV100 and implements only a
 * small subset of those older register maps.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_RV350_H
#define HW_DISPLAY_RV350_H

#include "qemu/units.h"
#include "qemu/main-loop.h"
#include "qemu/timer.h"
#include "hw/pci/pci_device.h"
#include "hw/display/edid.h"
#include "hw/display/i2c-ddc.h"
#include "hw/i2c/bitbang_i2c.h"
#include "ui/console.h"
#include "vga_int.h"
#include "qom/object.h"
#include "rv350_2d.h"
#include "rv350_cp.h"
#include "rv350_3d.h"

#define TYPE_RV350_VGA "rv350-vga"
OBJECT_DECLARE_SIMPLE_TYPE(RV350State, RV350_VGA)

/*
 * PCI identity.
 *
 * 1002:4150 is the RV350 AP device used by the Radeon 9600/9600 Pro
 * family.  The subsystem ID 1002:0002 is the "R9600 Pro primary (Asus OEM
 * for HP)" entry in pci.ids.  Both values are board/family facts, not guesses.
 */
#define RV350_PCI_VENDOR_ID             0x1002
#define RV350_PCI_DEVICE_ID             0x4150
#define RV350_PCI_SUBSYSTEM_VENDOR_ID   0x1002
#define RV350_PCI_SUBSYSTEM_ID          0x0002
#define RV350_PCI_REVISION              0x00

/* Radeon BAR layout for this family: BAR0 FB, BAR1 I/O, BAR2 MMIO, BAR3 ROM. */
#define RV350_MMIO_SIZE                 0x00010000
#define RV350_IO_SIZE                   0x00000100

/* Radeon 9600 Pro reference boards are normally equipped with 128 MiB. */
#define RV350_VRAM_SIZE_MB_DEFAULT      128
#define RV350_VRAM_SIZE_MB_MAX          512

/*
 * R300/RV350 PPLL reference clock.  The Radeon PLL block uses a 27 MHz
 * reference; the board VBIOS also carries a reference-frequency field which
 * can be used to override this once VBIOS parsing is implemented.
 */
#define RV350_PLL_REF_FREQ_HZ           27000000

/* Legacy interrupt routing.  Real boards use INTx (INTD on many RV350 PCB). */
#define RV350_PCI_INTERRUPT_PIN         1

/*
 * The subset of RV350 registers that is implemented so far.  This structure is
 * deliberately explicit rather than an opaque MMIO byte array so that every
 * read/write gets defined semantics and can be validated against the sources
 * listed in rv350_regs.h.
 */
typedef struct RV350Regs {
    uint32_t mm_index;
    uint32_t mm_data;

    uint32_t bios_scratch[8];

    uint32_t gen_int_cntl;
    uint32_t gen_int_status;

    uint32_t config_cntl;
    uint32_t config_xstrap;
    uint32_t config_bonds;
    uint32_t config_aper_0_base;
    uint32_t config_aper_1_base;
    uint32_t config_aper_size;
    uint32_t config_reg_1_base;
    uint32_t config_reg_aper_size;
    uint32_t host_path_cntl;
    uint32_t scratch_01ec;
    uint32_t scratch_057c;
    uint32_t gui_scratch[8];
    uint32_t scratch_umsk;
    uint32_t scratch_addr;

    uint32_t surface_cntl;
    uint32_t surface_lower[8];
    uint32_t surface_upper[8];
    uint32_t surface_info[8];

    uint32_t mem_cntl;
    uint32_t mem_timing_cntl;
    uint32_t mc_fb_location;
    uint32_t mc_agp_location;
    uint32_t mem_sdram_mode_reg;
    uint32_t mc_read_cntl_ab;

    uint32_t rbbm_soft_reset;

    /*
     * PLL / clock controller.  CLOCK_CNTL_INDEX selects the indirect PLL
     * register accessed through CLOCK_CNTL_DATA.  The remaining fields are
     * the explicit PPLL/P2PLL state needed to derive the pixel clock.
     */
    uint32_t clock_cntl_index;
    uint32_t clock_cntl_data;
    uint32_t ppll_cntl;
    uint32_t ppll_ref_div;
    uint32_t ppll_div[4];
    uint32_t p2pll_cntl;
    uint32_t p2pll_ref_div;
    uint32_t p2pll_div0;
    uint32_t vclk_ecp_cntl;
    uint32_t pixclks_cntl;
    uint32_t htotal_cntl;
    uint32_t htotal2_cntl;
    uint32_t pll_test_cntl;
    uint32_t pll_pwrmgt_cntl;
    uint32_t mclk_cntl;
    uint32_t mpll_cntl;
    uint32_t spll_cntl;
    uint32_t m_spll_ref_fb_div;
    uint32_t sclk_cntl;
    uint32_t sclk_cntl2;
    uint32_t sclk_more_cntl;
    uint32_t dac_cntl;

    /* Atomic-update staging for PPLL/P2PLL (R300/RV350 behavior). */
    bool ppll_update_pending;
    bool p2pll_update_pending;
    uint32_t ppll_pending_ref_div;
    uint32_t ppll_pending_div[4];
    uint32_t p2pll_pending_ref_div;
    uint32_t p2pll_pending_div0;

    /* DDC GPIO state. */
    uint32_t gpio_vga_ddc;
    uint32_t gpio_dvi_ddc;
    uint32_t gpio_monid;

    /* R300 memory-controller indirect aperture. */
    uint32_t mc_ind_index;
    uint32_t mc_ind_data;
    uint32_t mc_ind_regs[64];

    /* R100 PCI GART (AIC_*), used by AGP parts exposed as PCI. */
    uint32_t aic_cntl;
    uint32_t aic_pt_base;
    uint32_t aic_lo_addr;
    uint32_t aic_hi_addr;

    uint32_t cp_rb_base;
    uint32_t cp_rb_cntl;
    uint32_t cp_rb_rptr_addr;
    uint32_t cp_rb_rptr;
    uint32_t cp_rb_wptr;
    uint32_t cp_rb_wptr_delay;
    uint32_t cp_rb_rptr_wr;
    uint32_t cp_ib_base;
    uint32_t cp_ib_bufsz;
    uint32_t cp_csq_cntl;
    uint32_t cp_csq_mode;
    uint32_t cp_csq_addr;
    uint32_t cp_csq_data;
    uint32_t cp_csq_stat;
    uint32_t cp_csq2_stat;
    uint32_t cp_resync_addr;
    uint32_t cp_resync_data;

    /* IDCT work is not executed yet; never acknowledge an unhandled job. */
    uint32_t idct_rb_control;
    uint32_t idct_rb_rptr;
    uint32_t idct_rb_wptr;
    bool idct_work_pending;

    /* Display controller: CRTC1 and CRTC2 register state. */
    uint32_t crtc_gen_cntl;
    uint32_t crtc_ext_cntl;
    uint32_t crtc_h_total_disp;
    uint32_t crtc_h_sync_strt_wid;
    uint32_t crtc_v_total_disp;
    uint32_t crtc_v_sync_strt_wid;
    uint32_t crtc_offset;
    uint32_t crtc_offset_cntl;
    uint32_t crtc_pitch;
    uint32_t crtc_tile_x0_y0;
    uint32_t crtc_status;
    uint32_t display_base_addr;

    uint32_t cur_offset;
    uint32_t cur_hv_pos;
    uint32_t cur_hv_off;
    uint32_t cur_clr0;
    uint32_t cur_clr1;

    uint32_t crtc2_gen_cntl;
    uint32_t crtc2_ext_cntl;
    uint32_t crtc2_h_total_disp;
    uint32_t crtc2_h_sync_strt_wid;
    uint32_t crtc2_v_total_disp;
    uint32_t crtc2_v_sync_strt_wid;
    uint32_t crtc2_offset;
    uint32_t crtc2_offset_cntl;
    uint32_t crtc2_pitch;
    uint32_t crtc2_tile_x0_y0;
    uint32_t crtc2_status;
} RV350Regs;

/*
 * The active scanout geometry decoded from the CRTC registers.  This is kept
 * separately from the register file so display updates can cheaply detect a
 * mode change.
 */
typedef struct RV350DisplayMode {
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t offset;
    uint32_t bpp;
    uint32_t bytepp;
    bool tiled;
    bool microtiled;
    pixman_format_code_t format;
} RV350DisplayMode;

/*
 * Timing decoded from one CRTC.  Both CRTCs have independent timing state so
 * vblank and refresh calculations do not silently share the primary values.
 */
typedef struct RV350GART {
    bool enabled;
    uint64_t table_base;
    uint64_t aperture_base;
    uint64_t aperture_size;
    uint64_t translations;
    uint64_t faults;
} RV350GART;

typedef struct RV350DisplayTiming {
    bool valid;
    uint32_t htotal;
    uint32_t vtotal;
    uint32_t hdisp;
    uint32_t vdisp;
    uint32_t hsync_start;
    uint32_t hsync_end;
    uint32_t vsync_start;
    uint32_t vsync_end;
    uint64_t pixel_clock_hz;
    uint64_t frame_ns;
    uint32_t refresh_hz;
} RV350DisplayTiming;

typedef struct RV350Surface {
    struct RV350State *s;
    MemoryRegion mr;
    uint32_t base;
    uint32_t pitch;
    bool macro;
    unsigned micro;
} RV350Surface;

struct RV350State {
    PCIDevice pci_dev;

    /*
     * The legacy VGA state provides the VGA I/O ports, the legacy 0xa0000
     * aperture and the shared VRAM allocation.  RV350 MMIO/CP state is kept
     * separately in RV350Regs.
     */
    VGACommonState vga;

    /* BAR0: VRAM with the enabled HDP surfaces overlaid on it. */
    MemoryRegion aperture;
    RV350Surface surface[8];

    MemoryRegion mmio;
    MemoryRegion io;

    RV350Regs regs;
    RV3502DState twod;
    RV350CPState cp;
    RV3503DState r3d;

    /*
     * The VBIOS waits for MC_STATUS[1:0] == 3 after programming MEM_CNTL
     * and MEM_SDRAM_MODE_REG.  QEMU has no real memory controller to settle,
     * so the emulated controller marks its initialization complete when the
     * SDRAM mode register is programmed.
     */
    bool mc_ready;

    /*
     * Display output.  The console starts with the legacy VGA renderer and is
     * switched to the RV350 scanout renderer when an extended CRTC mode is
     * programmed.  This preserves VGA text mode for the BIOS/boot path.
     */
    QemuConsole *con;
    QEMUTimer vblank_timer;
    QEMUTimer pll_update_timer;
    RV350DisplayMode display_mode;
    RV350DisplayTiming crtc_timing[2];
    int64_t crtc_epoch_ns[2];
    RV350GART gart;
    bool display_mode_valid;
    bool display_crtc2;
    bool display_base_warned;
    /*
     * Set when the guest programs legacy VGA CRTC/graphics/sequencer state.
     * While set, VGACommonState owns the console; an RV350 CRTC MMIO write
     * clears it and hands the console back to the RV350 scanout path.
     */
    bool vga_legacy_active;

    /*
     * 8bpp scanout is palette-indexed; QEMU display surfaces are direct
     * color, so an owned conversion buffer is kept alive for the lifetime of
     * the current surface and freed when that surface is replaced.
     */
    uint8_t *palette_scanout;
    size_t palette_scanout_size;

    /* DDC/EDID on the VGA and DVI GPIO pins. */
    I2CBus *i2cbus;
    bitbang_i2c_interface bbi2c;
    I2CDDCState i2cddc;

    /* Enable verbose register tracing with rv350-vga,x-debug=on. */
    bool debug;
};

void rv350_regs_reset(RV350State *s);

uint64_t rv350_mmio_read(void *opaque, hwaddr addr, unsigned size);
void rv350_mmio_write(void *opaque, hwaddr addr, uint64_t value,
                      unsigned size);

void rv350_update_irq(RV350State *s);
void rv350_signal_gui_idle(RV350State *s);

void rv350_display_init(RV350State *s);
void rv350_display_init_legacy_io(RV350State *s, PCIDevice *dev);
void rv350_display_reset(RV350State *s);
void rv350_display_notify(RV350State *s);
uint32_t rv350_display_scanline(RV350State *s, bool second);
uint32_t rv350_display_frame(RV350State *s, bool second);
bool rv350_display_in_vblank(RV350State *s, bool second);
void rv350_display_enter_vga(RV350State *s);
void rv350_display_rv350_mode_write(RV350State *s);
void rv350_display_cleanup(RV350State *s);

void rv350_memory_init(RV350State *s);
void rv350_memory_reset(RV350State *s);
void rv350_surface_update(RV350State *s);
uint64_t rv350_tiled_offset(uint32_t pitch, unsigned bpp, bool macro,
                            unsigned micro, unsigned x, unsigned y);
uint32_t rv350_surface_translate(RV350State *s, uint32_t vram_offset);
void rv350_gart_update(RV350State *s);
bool rv350_mc_to_vram(RV350State *s, uint64_t mc_addr, size_t len,
                      uint32_t *vram_offset);
bool rv350_gart_translate(RV350State *s, uint64_t gpu_addr, uint64_t *phys);
int rv350_gpu_read(RV350State *s, uint64_t gpu_addr, void *buf, size_t len);
int rv350_gpu_write(RV350State *s, uint64_t gpu_addr, const void *buf,
                    size_t len);
int rv350_writeback(RV350State *s, uint32_t addr, uint32_t value);

void rv350_pll_init(RV350State *s);
void rv350_pll_reset(RV350State *s);
uint64_t rv350_pll_get_pixel_clock(RV350State *s, bool second);
void rv350_pll_apply_pending(RV350State *s);

extern const MemoryRegionOps rv350_mmio_ops;

#endif /* HW_DISPLAY_RV350_H */
