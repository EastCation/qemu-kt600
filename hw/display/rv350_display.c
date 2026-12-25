/*
 * ATI RV350 display controller
 *
 * Phase 2 models the primary/secondary CRTC scanout registers and presents the
 * selected VRAM rectangle through QEMU's DisplaySurface path.  While no
 * extended CRTC is enabled the console is delegated back to VGACommonState so
 * VGA text mode and the legacy boot path keep working.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "rv350.h"
#include "rv350_regs.h"
#include "qemu/log.h"
#include "qemu/bswap.h"
#include "ui/console.h"
#include "vga_regs.h"

#define RV350_CURSOR_WIDTH  64
#define RV350_CURSOR_HEIGHT 64

static void rv350_vga_io_log(RV350State *s, bool write, uint32_t addr,
                             uint32_t value)
{
    if (!s->debug) {
        return;
    }
    qemu_log_mask(LOG_UNIMP,
                  "rv350[%" PRId64 "ns]: VGA I/O %s addr=0x%03x width=1 "
                  "data=0x%02x\n",
                  qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),
                  write ? "write" : "read", addr, value & 0xff);
}

static bool rv350_vga_io_changes_mode(uint32_t addr)
{
    switch (addr) {
    case VGA_SEQ_I:
    case VGA_SEQ_D:
    case VGA_GFX_I:
    case VGA_GFX_D:
    case VGA_CRT_IC:
    case VGA_CRT_IM:
    case VGA_CRT_DC:
    case VGA_CRT_DM:
    case VGA_ATT_W:
    case VGA_MIS_W:
        return true;
    default:
        return false;
    }
}

static uint32_t rv350_vga_ioport_read(void *opaque, uint32_t addr)
{
    VGACommonState *vga = opaque;
    RV350State *s = container_of(vga, RV350State, vga);
    uint32_t value = vga_ioport_read(vga, addr);

    rv350_vga_io_log(s, false, addr, value);
    return value;
}

static void rv350_vga_ioport_write(void *opaque, uint32_t addr, uint32_t val)
{
    VGACommonState *vga = opaque;
    RV350State *s = container_of(vga, RV350State, vga);

    vga_ioport_write(vga, addr, val);
    rv350_vga_io_log(s, true, addr, val);

    if (rv350_vga_io_changes_mode(addr)) {
        rv350_display_enter_vga(s);
    }
}

static const MemoryRegionPortio rv350_vga_portio_list[] = {
    { 0x04,  2, 1, .read = rv350_vga_ioport_read,
                   .write = rv350_vga_ioport_write }, /* 3b4 */
    { 0x0a,  1, 1, .read = rv350_vga_ioport_read,
                   .write = rv350_vga_ioport_write }, /* 3ba */
    { 0x10, 16, 1, .read = rv350_vga_ioport_read,
                   .write = rv350_vga_ioport_write }, /* 3c0 */
    { 0x24,  2, 1, .read = rv350_vga_ioport_read,
                   .write = rv350_vga_ioport_write }, /* 3d4 */
    { 0x2a,  1, 1, .read = rv350_vga_ioport_read,
                   .write = rv350_vga_ioport_write }, /* 3da */
    PORTIO_END_OF_LIST(),
};

void rv350_display_init_legacy_io(RV350State *s, PCIDevice *dev)
{
    portio_list_init(&s->vga.vga_port_list, OBJECT(s),
                     rv350_vga_portio_list, &s->vga, "vga");
    portio_list_set_flush_coalesced(&s->vga.vga_port_list);
    portio_list_add(&s->vga.vga_port_list, pci_address_space_io(dev), 0x3b0);
}

static uint64_t rv350_display_frame_ns(RV350State *s, bool second)
{
    RV350DisplayTiming *t = &s->crtc_timing[second ? 1 : 0];

    if (!t->valid || !t->frame_ns) {
        return NANOSECONDS_PER_SECOND / 60;
    }
    return t->frame_ns;
}

static void rv350_display_timing(RV350State *s, bool second,
                                 RV350DisplayTiming *t)
{
    uint32_t gen_cntl = second ? s->regs.crtc2_gen_cntl :
                                 s->regs.crtc_gen_cntl;
    uint32_t h_total_disp = second ? s->regs.crtc2_h_total_disp :
                                     s->regs.crtc_h_total_disp;
    uint32_t v_total_disp = second ? s->regs.crtc2_v_total_disp :
                                     s->regs.crtc_v_total_disp;
    uint32_t h_sync = second ? s->regs.crtc2_h_sync_strt_wid :
                               s->regs.crtc_h_sync_strt_wid;
    uint32_t v_sync = second ? s->regs.crtc2_v_sync_strt_wid :
                               s->regs.crtc_v_sync_strt_wid;
    uint64_t vtotal, pixel_clock;

    memset(t, 0, sizeof(*t));
    if (!(gen_cntl & (second ? RV350_CRTC2_EN : RV350_CRTC_EN))) {
        return;
    }

    t->htotal = ((h_total_disp & RV350_CRTC_H_TOTAL_MASK) + 1) * 8;
    t->hdisp = (((h_total_disp >> 16) & 0x1ff) + 1) * 8;
    t->vtotal = (v_total_disp & RV350_CRTC_V_TOTAL_MASK) + 1;
    vtotal = t->vtotal;
    t->vdisp = ((v_total_disp >> 16) & 0x7ff) + 1;

    t->hsync_start = ((h_sync >> 3) & 0x3ff) * 8 + (h_sync & 7);
    t->hsync_end = t->hsync_start + (((h_sync >> 16) & 0x3f) * 8);
    t->vsync_start = v_sync & 0x7ff;
    t->vsync_end = t->vsync_start + ((v_sync >> 16) & 0x1f);

    pixel_clock = rv350_pll_get_pixel_clock(s, second);
    if (pixel_clock && t->htotal && vtotal) {
        t->pixel_clock_hz = pixel_clock;
        t->frame_ns = (uint64_t)NANOSECONDS_PER_SECOND * t->htotal * vtotal /
                      pixel_clock;
        if (t->frame_ns) {
            t->refresh_hz = (uint32_t)((uint64_t)NANOSECONDS_PER_SECOND /
                                       t->frame_ns);
        }
    }
    t->valid = true;
}

static uint64_t rv350_display_elapsed(RV350State *s, bool second)
{
    return MAX(qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) -
               s->crtc_epoch_ns[second], 0);
}

uint32_t rv350_display_scanline(RV350State *s, bool second)
{
    RV350DisplayTiming *t = &s->crtc_timing[second];
    uint64_t frame = rv350_display_frame_ns(s, second);

    if (!t->valid) {
        return 0;
    }
    return (rv350_display_elapsed(s, second) % frame) * t->vtotal / frame;
}

uint32_t rv350_display_frame(RV350State *s, bool second)
{
    if (!s->crtc_timing[second].valid) {
        return 0;
    }
    return rv350_display_elapsed(s, second) / rv350_display_frame_ns(s, second);
}

bool rv350_display_in_vblank(RV350State *s, bool second)
{
    RV350DisplayTiming *t = &s->crtc_timing[second];

    return t->valid && rv350_display_scanline(s, second) >= t->vdisp;
}

/*
 * DISPLAY_BASE_ADDR is the bus address of the VRAM base.  CRTC_OFFSET is
 * relative to that base.  In this device model BAR0 maps the whole VRAM at
 * s->vga.vram_ptr, so the scanout pointer is vram_ptr + CRTC_OFFSET.  A guest
 * that programs a different display base cannot be translated without a real
 * bus-address mapping; report it rather than silently displaying wrong data.
 */
static void rv350_display_check_base(RV350State *s)
{
    pcibus_t bar0;

    if (s->display_base_warned || !s->regs.display_base_addr) {
        return;
    }
    bar0 = pci_get_bar_addr(&s->pci_dev, 0);
    if (bar0 != PCI_BAR_UNMAPPED &&
        (uint64_t)s->regs.display_base_addr != (uint64_t)bar0) {
        qemu_log_mask(LOG_UNIMP,
                      "rv350: DISPLAY_BASE_ADDR=0x%08x differs from BAR0="
                      "0x%" PRIx64 "; CRTC_OFFSET remains VRAM-relative\n",
                      s->regs.display_base_addr, (uint64_t)bar0);
        s->display_base_warned = true;
    }
}

static bool rv350_display_crtc_mode(RV350State *s, bool second,
                                    RV350DisplayMode *mode)
{
    uint32_t gen_cntl = second ? s->regs.crtc2_gen_cntl :
                                 s->regs.crtc_gen_cntl;
    uint32_t h_total_disp = second ? s->regs.crtc2_h_total_disp :
                                     s->regs.crtc_h_total_disp;
    uint32_t v_total_disp = second ? s->regs.crtc2_v_total_disp :
                                     s->regs.crtc_v_total_disp;
    uint32_t pitch_reg = second ? s->regs.crtc2_pitch :
                                  s->regs.crtc_pitch;
    uint32_t crtc_offset = second ? s->regs.crtc2_offset :
                                    s->regs.crtc_offset;
    uint32_t offset_cntl = second ? s->regs.crtc2_offset_cntl :
                                    s->regs.crtc_offset_cntl;
    uint32_t width_units, height, pitch_units;
    uint32_t bpp, bytepp;
    pixman_format_code_t format;

    if (!(gen_cntl & (second ? RV350_CRTC2_EN : RV350_CRTC_EN))) {
        return false;
    }
    if (!second && (s->regs.crtc_ext_cntl & RV350_CRTC_EXT_DISPLAY_DIS)) {
        return false;
    }

    switch (gen_cntl & RV350_CRTC_PIX_WIDTH_MASK) {
    case RV350_CRTC_PIX_WIDTH_15BPP:
        bpp = 15;
        bytepp = 2;
        format = PIXMAN_x1r5g5b5;
        break;
    case RV350_CRTC_PIX_WIDTH_16BPP:
        bpp = 16;
        bytepp = 2;
        format = PIXMAN_r5g6b5;
        break;
    case RV350_CRTC_PIX_WIDTH_24BPP:
        bpp = 24;
        bytepp = 3;
        format = PIXMAN_LE_r8g8b8;
        break;
    case RV350_CRTC_PIX_WIDTH_32BPP:
        bpp = 32;
        bytepp = 4;
        format = PIXMAN_LE_x8r8g8b8;
        break;
    case RV350_CRTC_PIX_WIDTH_8BPP:
        /*
         * The RV350 reads 8-bit indices from VRAM.  QEMU display surfaces are
         * direct color, so rv350_gfx_update() converts through the VGA DAC
         * palette into an owned x8r8g8b8 buffer.
         */
        bpp = 8;
        bytepp = 1;
        format = PIXMAN_LE_x8r8g8b8;
        break;
    default:
        qemu_log_mask(LOG_UNIMP, "rv350: unsupported CRTC pixel width 0x%x\n",
                      (gen_cntl & RV350_CRTC_PIX_WIDTH_MASK) >>
                      RV350_CRTC_PIX_WIDTH_SHIFT);
        return false;
    }

    width_units = ((h_total_disp >> 16) & 0x1ff) + 1;
    height = ((v_total_disp >> 16) & 0x7ff) + 1;
    pitch_units = pitch_reg & RV350_CRTC_PITCH_MASK;
    if (!pitch_units) {
        pitch_units = width_units;
    }

    mode->width = width_units * 8;
    mode->height = height;
    mode->pitch = pitch_units * 8 * bytepp;
    mode->offset = crtc_offset & RV350_CRTC_OFFSET_MASK;
    mode->bpp = bpp;
    mode->bytepp = bytepp;
    mode->tiled = !!(offset_cntl & RV350_CRTC_TILE_EN);
    mode->microtiled = !!(offset_cntl & RV350_CRTC_MICRO_TILE_EN);
    mode->format = format;

    if (mode->width < 64 || mode->height < 64 ||
        mode->width > 4096 || mode->height > 2048) {
        return false;
    }
    if (mode->pitch < mode->width * bytepp) {
        return false;
    }
    if ((uint64_t)mode->offset + (uint64_t)mode->pitch * mode->height >
        s->vga.vram_size) {
        return false;
    }

    return true;
}

static bool rv350_display_get_mode(RV350State *s, RV350DisplayMode *mode)
{
    if (rv350_display_crtc_mode(s, false, mode)) {
        s->display_crtc2 = false;
        return true;
    }
    if (rv350_display_crtc_mode(s, true, mode)) {
        s->display_crtc2 = true;
        return true;
    }
    return false;
}

static uint32_t rv350_palette_color(VGACommonState *vga, unsigned index)
{
    const uint8_t *rgb = &vga->palette[index * 3];

    if (vga->dac_8bit) {
        return 0xff000000 | (rgb[0] << 16) | (rgb[1] << 8) | rgb[2];
    }
    return 0xff000000 | (c6_to_8(rgb[0]) << 16) |
           (c6_to_8(rgb[1]) << 8) | c6_to_8(rgb[2]);
}

static bool rv350_display_tiled_offset(const RV350DisplayMode *mode,
                                       uint32_t x, uint32_t y,
                                       size_t *offset)
{
    uint32_t tile_width, tile_row_bytes, tile_bytes;
    uint64_t off;

    if (mode->microtiled) {
        *offset = mode->offset + rv350_tiled_offset(mode->pitch,
                                                   mode->bytepp, mode->tiled,
                                                   true, x, y);
        return true;
    }

    switch (mode->bpp) {
    case 8:
        tile_width = 256;
        break;
    case 15:
    case 16:
        tile_width = 128;
        break;
    case 24:
        tile_width = 64;
        break;
    case 32:
        tile_width = 64;
        break;
    default:
        return false;
    }

    tile_row_bytes = tile_width * mode->bytepp;
    tile_bytes = tile_row_bytes * 8;
    if (!mode->pitch || mode->pitch % tile_row_bytes) {
        return false;
    }

    off = mode->offset;
    off += (uint64_t)(y / 8) * mode->pitch * 8;
    off += (uint64_t)(x / tile_width) * tile_bytes;
    off += (uint64_t)(y & 7) * tile_row_bytes;
    off += (uint64_t)(x % tile_width) * mode->bytepp;
    *offset = off;
    return true;
}

static bool rv350_gfx_update(void *opaque)
{
    RV350State *s = opaque;
    RV350DisplayMode *mode = &s->display_mode;
    DisplaySurface *ds;
    uint8_t *old_scanout = s->palette_scanout;
    uint8_t *new_scanout = NULL;
    size_t buffer_size = 0;

    if (!s->display_mode_valid) {
        return true;
    }

    if (s->debug) {
        qemu_log_mask(LOG_UNIMP,
                      "rv350-display: update %ux%u bpp=%u pitch=%u offset=%08x "
                      "tiled=%u fmt=%x bytes=%02x%02x%02x%02x\n",
                      mode->width, mode->height, mode->bpp, mode->pitch,
                      mode->offset, mode->tiled, mode->format,
                      s->vga.vram_ptr[mode->offset + 0],
                      s->vga.vram_ptr[mode->offset + 1],
                      s->vga.vram_ptr[mode->offset + 2],
                      s->vga.vram_ptr[mode->offset + 3]);
    }

    if (mode->tiled || mode->microtiled || mode->bpp == 8) {
        uint8_t *dst;
        uint32_t x, y;
        unsigned out_bytepp = mode->bpp == 8 ? 4 : mode->bytepp;

        buffer_size = (size_t)mode->width * mode->height * out_bytepp;
        new_scanout = g_malloc(buffer_size);
        dst = new_scanout;
        for (y = 0; y < mode->height; y++) {
            for (x = 0; x < mode->width; x++) {
                size_t src_offset;

                if (mode->tiled || mode->microtiled) {
                    if (!rv350_display_tiled_offset(mode, x, y,
                                                   &src_offset)) {
                        g_free(new_scanout);
                        new_scanout = NULL;
                        buffer_size = 0;
                        goto fallback;
                    }
                } else {
                    src_offset = mode->offset + (size_t)y * mode->pitch +
                                 (size_t)x * mode->bytepp;
                }

                if (src_offset > s->vga.vram_size - mode->bytepp) {
                    g_free(new_scanout);
                    return true;
                }

                if (mode->bpp == 8) {
                    uint32_t color = rv350_palette_color(
                        &s->vga, s->vga.vram_ptr[src_offset]);
                    stl_le_p(dst, color);
                    dst += 4;
                } else {
                    memcpy(dst, s->vga.vram_ptr + src_offset,
                           mode->bytepp);
                    dst += mode->bytepp;
                }
            }
        }
        ds = qemu_create_displaysurface_from(mode->width, mode->height,
                                             mode->bpp == 8 ?
                                             PIXMAN_LE_x8r8g8b8 :
                                             mode->format,
                                             mode->width * out_bytepp,
                                             new_scanout);
    } else {
fallback:
        ds = qemu_create_displaysurface_from(mode->width, mode->height,
                                             mode->format, mode->pitch,
                                             s->vga.vram_ptr + mode->offset);
    }

    qemu_console_set_surface(s->con, ds);
    qemu_console_update_full(s->con);

    /*
     * qemu_console_set_surface() has dropped the old surface before this
     * point, so the old conversion buffer can be released safely.
     */
    g_free(old_scanout);
    s->palette_scanout = new_scanout;
    s->palette_scanout_size = buffer_size;
    return true;
}

static const GraphicHwOps rv350_gfx_ops = {
    .gfx_update = rv350_gfx_update,
};

static void rv350_display_cursor_update(RV350State *s)
{
    uint32_t gen_cntl = s->regs.crtc_gen_cntl;
    uint32_t mode;
    uint32_t offset;
    uint32_t x, y, xoff, yoff;
    QEMUCursor *cursor;
    const uint8_t *vram;
    int px, py;

    if (!s->con) {
        return;
    }

    if (!(gen_cntl & RV350_CRTC_CUR_EN)) {
        qemu_console_set_mouse(s->con, 0, 0, false);
        qemu_console_set_cursor(s->con, cursor_builtin_hidden());
        return;
    }

    mode = (gen_cntl & RV350_CRTC_CUR_MODE_MASK) >>
           RV350_CRTC_CUR_MODE_SHIFT;
    if (mode == RV350_CRTC_CUR_MODE_24BPP) {
        unsigned width, height;

        xoff = (s->regs.cur_hv_off >> 16) & 63;
        yoff = s->regs.cur_hv_off & 63;
        width = RV350_CURSOR_WIDTH - xoff;
        height = RV350_CURSOR_HEIGHT - yoff;
        offset = s->regs.cur_offset & RV350_CRTC_OFFSET_MASK;
        if ((uint64_t)offset + height * RV350_CURSOR_WIDTH * 4 >
            s->vga.vram_size) {
            return;
        }

        cursor = cursor_alloc(width, height);
        /* OFFSET includes skipped rows; OFF clips columns, not hotspots. */
        for (py = 0; py < height; py++) {
            for (px = 0; px < width; px++) {
                cursor->data[py * width + px] = ldl_le_p(
                    s->vga.vram_ptr + offset +
                    (py * RV350_CURSOR_WIDTH + px + xoff) * 4);
            }
        }
        cursor->hotspot_from_position = true;
        qemu_console_set_cursor(s->con, cursor);
        qemu_console_set_mouse(s->con,
                               (s->regs.cur_hv_pos >> 16) & 0x3fff,
                               s->regs.cur_hv_pos & 0x3fff, true);
        cursor_unref(cursor);
        return;
    }
    if (mode != RV350_CRTC_CUR_MODE_MONO &&
        mode != RV350_CRTC_CUR_MODE_24BPP) {
        qemu_log_mask(LOG_UNIMP, "rv350: unsupported cursor mode %u\n", mode);
        return;
    }

    xoff = (s->regs.cur_hv_off >> 16) & 0x3fff;
    yoff = s->regs.cur_hv_off & 0x3fff;

    offset = s->regs.cur_offset & RV350_CRTC_OFFSET_MASK;
    if (mode == RV350_CRTC_CUR_MODE_MONO) {
        uint32_t hotspot_bytes = yoff * 8;
        uint32_t cursor_bytes =
            RV350_CURSOR_WIDTH / 8 * RV350_CURSOR_HEIGHT;

        /*
         * Legacy cursor offsets are relative to the hotspot row.  The
         * software cursor image starts above it, so remove the vertical
         * hotspot offset before reading.  Reject underflow: a disabled or
         * partially programmed cursor must not turn into an out-of-bounds
         * VRAM read.
         */
        if (hotspot_bytes > offset) {
            return;
        }
        offset -= hotspot_bytes;
        if (offset > s->vga.vram_size ||
            cursor_bytes > s->vga.vram_size - offset) {
            return;
        }
    } else {
        uint32_t hotspot_bytes = yoff * RV350_CURSOR_WIDTH * 4;
        uint32_t cursor_bytes = RV350_CURSOR_WIDTH * RV350_CURSOR_HEIGHT * 4;

        if (hotspot_bytes > offset) {
            return;
        }
        offset -= hotspot_bytes;
        if (offset > s->vga.vram_size ||
            cursor_bytes > s->vga.vram_size - offset) {
            return;
        }
    }

    vram = s->vga.vram_ptr;
    cursor = cursor_alloc(RV350_CURSOR_WIDTH, RV350_CURSOR_HEIGHT);

    if (mode == RV350_CRTC_CUR_MODE_MONO) {
        for (py = 0; py < RV350_CURSOR_HEIGHT; py++) {
            const uint8_t *row = vram + offset + py * 8;
            for (px = 0; px < RV350_CURSOR_WIDTH; px++) {
                unsigned bit = (row[px >> 3] >> (7 - (px & 7))) & 1;
                uint32_t color = bit ? s->regs.cur_clr1 : s->regs.cur_clr0;
                cursor->data[py * RV350_CURSOR_WIDTH + px] =
                    0xff000000 | color;
            }
        }
    } else {
        for (py = 0; py < RV350_CURSOR_HEIGHT; py++) {
            const uint32_t *row =
                (const uint32_t *)(vram + offset +
                                   py * RV350_CURSOR_WIDTH * 4);
            for (px = 0; px < RV350_CURSOR_WIDTH; px++) {
                /*
                 * The 24-bit legacy cursor is 32-bit ARGB in VRAM.  Preserve
                 * the alpha byte: forcing it opaque turns the transparent
                 * border around the cursor into a black square.
                 */
                cursor->data[py * RV350_CURSOR_WIDTH + px] = row[px];
            }
        }
    }

    x = (s->regs.cur_hv_pos >> 16) & 0x3fff;
    y = s->regs.cur_hv_pos & 0x3fff;
    cursor->hot_x = xoff;
    cursor->hot_y = yoff;

    qemu_console_set_cursor(s->con, cursor);
    qemu_console_set_mouse(s->con, x + xoff, y + yoff, true);
    cursor_unref(cursor);
}

static void rv350_vblank(void *opaque)
{
    RV350State *s = opaque;
    uint32_t int_bit;

    if (!s->display_mode_valid) {
        return;
    }

    if (s->display_crtc2) {
        s->regs.crtc2_status |= RV350_CRTC2_VBLANK_CUR |
                                RV350_CRTC2_VBLANK_SAVE;
        int_bit = RV350_CRTC2_VBLANK_STAT;
    } else {
        s->regs.crtc_status |= RV350_CRTC_VBLANK_CUR |
                               RV350_CRTC_VBLANK_SAVE;
        int_bit = RV350_CRTC_VBLANK_STAT;
    }
    s->regs.gen_int_status |= int_bit;
    rv350_update_irq(s);

    timer_mod(&s->vblank_timer,
              qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
              rv350_display_frame_ns(s, s->display_crtc2));
}

void rv350_display_enter_vga(RV350State *s)
{
    if (!s->con) {
        return;
    }

    s->vga_legacy_active = true;
    s->display_mode_valid = false;
    s->display_crtc2 = false;
    timer_del(&s->vblank_timer);

    /*
     * Do not call qemu_console_hw_update() from a VGA I/O handler.  SDL
     * refreshes the console from the main loop and will invoke vga_ops
     * there.  Updating the display synchronously from the I/O path can
     * deadlock under the SDL backend.  Keep the old palette buffer alive
     * until a later update/reset replaces the surface.
     */
    qemu_graphic_console_set_hwops(s->con, s->vga.hw_ops, &s->vga);
}

void rv350_display_rv350_mode_write(RV350State *s)
{
    s->vga_legacy_active = false;
    rv350_display_notify(s);
}

void rv350_display_notify(RV350State *s)
{
    RV350DisplayMode mode;
    bool valid;

    if (!s->con) {
        return;
    }

    if (s->vga_legacy_active) {
        return;
    }

    rv350_display_check_base(s);
    for (unsigned i = 0; i < 2; i++) {
        RV350DisplayTiming timing;

        rv350_display_timing(s, i, &timing);
        if (memcmp(&timing, &s->crtc_timing[i], sizeof(timing))) {
            s->crtc_epoch_ns[i] = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
            s->crtc_timing[i] = timing;
        }
    }
    valid = rv350_display_get_mode(s, &mode);

    if (valid) {
        if (!s->display_mode_valid) {
            qemu_graphic_console_set_hwops(s->con, &rv350_gfx_ops, s);
            s->display_mode_valid = true;
        }
        s->display_mode = mode;
        {
            RV350DisplayTiming *t = &s->crtc_timing[s->display_crtc2];
            uint64_t frame = rv350_display_frame_ns(s, s->display_crtc2);
            uint64_t phase = rv350_display_elapsed(s, s->display_crtc2) % frame;
            uint64_t blank = t->vtotal ?
                DIV_ROUND_UP(frame * t->vdisp, t->vtotal) : frame;

            timer_mod(&s->vblank_timer,
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                      (blank > phase ? blank - phase : frame - phase + blank));
        }
    } else {
        if (s->display_mode_valid) {
            s->display_mode_valid = false;
            qemu_graphic_console_set_hwops(s->con, s->vga.hw_ops, &s->vga);
        }
        timer_del(&s->vblank_timer);
        s->regs.crtc_status &= ~RV350_CRTC_VBLANK_CUR;
        s->regs.crtc2_status &= ~RV350_CRTC2_VBLANK_CUR;
    }

    rv350_display_cursor_update(s);
}

void rv350_display_reset(RV350State *s)
{
    if (!s->con) {
        return;
    }

    rv350_pll_reset(s);
    timer_del(&s->vblank_timer);
    s->display_mode_valid = false;
    s->display_crtc2 = false;
    s->display_base_warned = false;
    s->vga_legacy_active = false;
    memset(&s->display_mode, 0, sizeof(s->display_mode));
    memset(s->crtc_timing, 0, sizeof(s->crtc_timing));
    memset(s->crtc_epoch_ns, 0, sizeof(s->crtc_epoch_ns));

    qemu_console_set_mouse(s->con, 0, 0, false);
    qemu_console_set_cursor(s->con, cursor_builtin_hidden());
    qemu_graphic_console_set_hwops(s->con, s->vga.hw_ops, &s->vga);
    qemu_console_hw_update(s->con);

    g_free(s->palette_scanout);
    s->palette_scanout = NULL;
    s->palette_scanout_size = 0;
}

void rv350_display_cleanup(RV350State *s)
{
    if (s->con) {
        rv350_display_reset(s);
        qemu_graphic_console_close(s->con);
        s->con = NULL;
    }
    g_free(s->palette_scanout);
    s->palette_scanout = NULL;
    s->palette_scanout_size = 0;
}

void rv350_display_init(RV350State *s)
{
    memory_region_set_log(&s->vga.vram, true, DIRTY_MEMORY_VGA);

    s->con = qemu_graphic_console_create(DEVICE(s), 0, s->vga.hw_ops, &s->vga);
    s->vga.con = s->con;
    timer_init_ns(&s->vblank_timer, QEMU_CLOCK_VIRTUAL, rv350_vblank, s);
    rv350_pll_init(s);
}
