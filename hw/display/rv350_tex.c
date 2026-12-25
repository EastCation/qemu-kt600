/*
 * ATI RV350 texture address translation, format decode and sampling.
 *
 * This is a linear reference sampler.  The register layout is from Linux
 * r300_reg.h; the format component order and swizzle fields follow the Mesa
 * r300 texture description.  The mip level layout is the non-tiled R300
 * alignment model used by Mesa r300_setup_miptree().  Tiled, compressed and
 * cube surfaces are rejected.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include "rv350.h"
#include "rv350_3d_regs.h"
#include "rv350_tex.h"
#include "qemu/log.h"

typedef struct RV350TexDesc {
    uint32_t format;
    uint32_t width;
    uint32_t height;
    uint32_t bpp;
    uint32_t base;
    uint32_t filter0;
    uint32_t format1;
    uint32_t border;
    unsigned levels;
    unsigned min_level;
    unsigned pitch_texels;
    unsigned wrap_s;
    unsigned wrap_t;
    bool pitch_en;
    bool linear;
    bool mip_enabled;
    bool macro;
    unsigned micro;
} RV350TexDesc;

static bool rv350_tex_bpp(uint32_t format, uint32_t *bpp)
{
    switch (format) {
    case RV350_3D_TX_FORMAT_Y8X8:
    case RV350_3D_TX_FORMAT_W4Z4Y4X4:
    case RV350_3D_TX_FORMAT_W1Z5Y5X5:
    case RV350_3D_TX_FORMAT_Z5Y6X5:
        *bpp = 2;
        return true;
    case RV350_3D_TX_FORMAT_W8Z8Y8X8:
    case RV350_3D_TX_FORMAT_A8R8G8B8:
        *bpp = 4;
        return true;
    default:
        return false;
    }
}

bool rv350_tex_format_supported(uint32_t format)
{
    uint32_t bpp;

    return rv350_tex_bpp(format, &bpp);
}

static bool rv350_tex_desc(RV350State *s, unsigned unit, RV350TexDesc *desc)
{
    RV3503DState *r = &s->r3d;
    uint32_t size, offset, format, pitch;
    uint32_t filter = (r->tx_filter0[unit] >> RV350_3D_TX_MAG_FILTER_SHIFT) &
                      RV350_3D_TX_MAG_FILTER_MASK;
    uint32_t min_filter = (r->tx_filter0[unit] >>
                           RV350_3D_TX_MIN_FILTER_SHIFT) &
                          RV350_3D_TX_MIN_FILTER_MASK;

    if (unit >= RV350_3D_MAX_TEXTURE_UNITS ||
        !(r->tx_enable & (1u << unit))) {
        return false;
    }

    size = r->tx_size[unit];
    offset = r->tx_offset[unit];
    format = r->tx_format[unit];
    pitch = r->tx_pitch[unit];

    if (size & RV350_3D_TX_SIZE_PROJECTED ||
        format & RV350_3D_TX_FORMAT_CUBE_MAP ||
        offset & 0x3u) {
        return false;
    }
    if (!rv350_tex_bpp(format & RV350_3D_TX_FORMAT_MASK, &desc->bpp)) {
        return false;
    }
    if ((format >> RV350_3D_TX_FORMAT_SIGNED_SHIFT) & 0xfu) {
        return false;
    }

    desc->format = format & RV350_3D_TX_FORMAT_MASK;
    desc->width = (size & RV350_3D_TX_SIZE_WIDTH_MASK) + 1u;
    desc->height = ((size >> RV350_3D_TX_SIZE_HEIGHT_SHIFT) &
                    RV350_3D_TX_SIZE_HEIGHT_MASK) + 1u;
    desc->base = offset & RV350_3D_TX_OFFSET_MASK;
    desc->macro = !!(offset & RV350_3D_TX_OFFSET_MACRO_TILE);
    desc->micro = (offset >> 3) & 3u;
    if (desc->micro == 3 || (desc->micro == 2 && desc->bpp != 2)) {
        return false;
    }
    desc->levels = (size >> RV350_3D_TX_SIZE_MAX_MIP_SHIFT) &
                   RV350_3D_TX_SIZE_MAX_MIP_MASK;
    desc->min_level = (r->tx_filter0[unit] >> 17) & 0xfu;
    desc->pitch_en = !!(size & RV350_3D_TX_SIZE_PITCH_EN);
    desc->pitch_texels = (pitch & 0x1fffu) + 1u;
    desc->filter0 = r->tx_filter0[unit];
    desc->format1 = r->tx_format[unit];
    desc->border = r->tx_border[unit];
    desc->wrap_s = desc->filter0 & RV350_3D_TX_WRAP_S_MASK;
    desc->wrap_t = (desc->filter0 >> RV350_3D_TX_WRAP_T_SHIFT) &
                   RV350_3D_TX_WRAP_T_MASK;
    desc->linear = filter == RV350_3D_TX_FILTER_LINEAR;
    desc->mip_enabled = desc->levels && min_filter >= 5;

    return desc->width && desc->height && desc->bpp;
}

static int rv350_tex_wrap(int coord, int size, unsigned mode)
{
    switch (mode) {
    case RV350_3D_TX_REPEAT: {
        int m = coord % size;

        return m < 0 ? m + size : m;
    }
    case RV350_3D_TX_MIRRORED: {
        int period = size * 2;
        int m = coord % period;

        m = m < 0 ? m + period : m;
        return m < size ? m : period - 1 - m;
    }
    case RV350_3D_TX_CLAMP_TO_BORDER:
        return (coord < 0 || coord >= size) ? -1 : coord;
    case RV350_3D_TX_CLAMP_TO_EDGE:
    case RV350_3D_TX_CLAMP:
    default:
        return coord < 0 ? 0 : (coord >= size ? size - 1 : coord);
    }
}

static void rv350_tex_unpack(const RV350TexDesc *desc, const uint8_t *raw,
                             float out[4])
{
    uint32_t value = 0;
    unsigned c;

    memcpy(&value, raw, desc->bpp);
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;

    switch (desc->format) {
    case RV350_3D_TX_FORMAT_Y8X8:
        out[0] = raw[0] / 255.0f;
        out[1] = raw[1] / 255.0f;
        break;
    case RV350_3D_TX_FORMAT_Z5Y6X5:
        out[0] = (value & 0x1fu) / 31.0f;
        out[1] = ((value >> 5) & 0x3fu) / 63.0f;
        out[2] = ((value >> 11) & 0x1fu) / 31.0f;
        break;
    case RV350_3D_TX_FORMAT_W4Z4Y4X4:
        for (c = 0; c < 4; c++) {
            out[c] = ((value >> (4u * c)) & 0xfu) / 15.0f;
        }
        break;
    case RV350_3D_TX_FORMAT_W1Z5Y5X5:
        out[0] = (value & 0x1fu) / 31.0f;
        out[1] = ((value >> 5) & 0x1fu) / 31.0f;
        out[2] = ((value >> 10) & 0x1fu) / 31.0f;
        out[3] = (value >> 15) & 1u;
        break;
    case RV350_3D_TX_FORMAT_W8Z8Y8X8:
    case RV350_3D_TX_FORMAT_A8R8G8B8:
        for (c = 0; c < 4; c++) {
            out[c] = raw[c] / 255.0f;
        }
        break;
    default:
        break;
    }
}

static void rv350_tex_swizzle(const RV350TexDesc *desc, float out[4])
{
    static const unsigned shifts[4] = {
        RV350_3D_TX_FORMAT_R_SHIFT,
        RV350_3D_TX_FORMAT_G_SHIFT,
        RV350_3D_TX_FORMAT_B_SHIFT,
        RV350_3D_TX_FORMAT_A_SHIFT,
    };
    float raw[4];
    unsigned c;

    memcpy(raw, out, sizeof(raw));
    for (c = 0; c < 4; c++) {
        unsigned sel = (desc->format1 >> shifts[c]) & 7u;

        if (sel < 4) {
            out[c] = raw[sel];
        } else if (sel == 5) {
            out[c] = 1.0f;
        } else if (sel == 6 || sel == 7) {
            float v = 2.0f * raw[sel == 6 ? 2 : 3];

            out[c] = v > 1.0f ? 0.0f : v;
        } else {
            out[c] = 0.0f;
        }
    }
}

static unsigned rv350_tex_pot(unsigned value)
{
    unsigned result = 1;

    while (result < value) {
        result <<= 1;
    }
    return result;
}

static unsigned rv350_tex_align(unsigned value, unsigned alignment)
{
    return (value + alignment - 1u) / alignment * alignment;
}

static uint32_t rv350_tex_level_layout(const RV350TexDesc *desc,
                                       unsigned level, uint32_t *stride)
{
    uint32_t offset = 0;
    unsigned i;

    for (i = 0; i <= level; i++) {
        unsigned width = desc->width >> i;
        unsigned height = desc->height >> i;
        unsigned width_align = desc->bpp == 2 ? 16u : 8u;
        uint32_t level_stride, layer;

        if (!width) {
            width = 1;
        }
        if (!height) {
            height = 1;
        }
        if (desc->levels) {
            height = rv350_tex_pot(height);
        }
        level_stride = (desc->pitch_en && i == 0) ?
                       desc->pitch_texels * desc->bpp :
                       rv350_tex_align(width, width_align) * desc->bpp;
        layer = level_stride * height;
        if (i == level) {
            *stride = level_stride;
            return offset;
        }
        offset += layer;
    }
    return 0;
}

static bool rv350_tex_fetch(RV350State *s, const RV350TexDesc *desc,
                            uint32_t base, uint32_t stride,
                            unsigned width, unsigned height,
                            int x, int y, float out[4])
{
    int sx = rv350_tex_wrap(x, width, desc->wrap_s);
    int sy = rv350_tex_wrap(y, height, desc->wrap_t);
    uint8_t raw[4] = { 0 };
    uint64_t addr;

    if (sx < 0 || sy < 0) {
        out[0] = (desc->border & 0xffu) / 255.0f;
        out[1] = ((desc->border >> 8) & 0xffu) / 255.0f;
        out[2] = ((desc->border >> 16) & 0xffu) / 255.0f;
        out[3] = ((desc->border >> 24) & 0xffu) / 255.0f;
        return true;
    }

    addr = (uint64_t)base + rv350_tiled_offset(stride, desc->bpp,
                                              desc->macro, desc->micro, sx, sy);
    if (rv350_gpu_read(s, addr, raw, desc->bpp) != 0) {
        return false;
    }
    rv350_tex_unpack(desc, raw, out);
    rv350_tex_swizzle(desc, out);
    return true;
}

bool rv350_tex_sample_lod(RV350State *s, unsigned unit, const float coord[4],
                          float lod, float out[4])
{
    RV350TexDesc desc;
    uint32_t base, stride = 0;
    unsigned width, height, level = 0;
    float u, v;
    int x, y;

    if (!rv350_tex_desc(s, unit, &desc)) {
        out[0] = out[1] = out[2] = 0.0f;
        out[3] = 1.0f;
        return false;
    }

    if (desc.mip_enabled) {
        level = (unsigned)floorf(lod + 0.5f);
        if (level < desc.min_level) {
            level = desc.min_level;
        }
        if (level > desc.levels) {
            level = desc.levels;
        }
    }
    width = desc.width >> level;
    height = desc.height >> level;
    if (!width) {
        width = 1;
    }
    if (!height) {
        height = 1;
    }
    base = desc.base + rv350_tex_level_layout(&desc, level, &stride);
    u = coord[0] * width;
    v = coord[1] * height;

    if (!desc.linear) {
        x = (int)floorf(u);
        y = (int)floorf(v);
        return rv350_tex_fetch(s, &desc, base, stride, width, height,
                               x, y, out);
    }

    {
        float fu = u - 0.5f, fv = v - 0.5f;
        int x0 = (int)floorf(fu), y0 = (int)floorf(fv);
        float ax = fu - x0, ay = fv - y0;
        float t00[4], t10[4], t01[4], t11[4];
        unsigned c;

        if (!rv350_tex_fetch(s, &desc, base, stride, width, height,
                             x0, y0, t00) ||
            !rv350_tex_fetch(s, &desc, base, stride, width, height,
                             x0 + 1, y0, t10) ||
            !rv350_tex_fetch(s, &desc, base, stride, width, height,
                             x0, y0 + 1, t01) ||
            !rv350_tex_fetch(s, &desc, base, stride, width, height,
                             x0 + 1, y0 + 1, t11)) {
            return false;
        }
        for (c = 0; c < 4; c++) {
            float top = t00[c] + (t10[c] - t00[c]) * ax;
            float bot = t01[c] + (t11[c] - t01[c]) * ax;

            out[c] = top + (bot - top) * ay;
        }
    }
    return true;
}

bool rv350_tex_sample(RV350State *s, unsigned unit, const float coord[4],
                      float out[4])
{
    return rv350_tex_sample_lod(s, unit, coord, 0.0f, out);
}
