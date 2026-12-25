/*
 * ATI RV350 fragment and per-pixel processing foundation.
 *
 * The fragment program decoder follows the R300 US register layout.  The
 * initial implementation supports one node, the common RGB/alpha ALU
 * operations, TEX/KIL, and a small RS-to-temp bridge: temp 0 is colour 0 and
 * temp 1 is texture coordinate 0.  This bridge is deliberately explicit; it
 * is not presented as the full RS interpolator-programming model.
 *
 * Depth/stencil, alpha test, colour write mask, alpha blending and the common
 * RB3D colour formats are implemented in the software reference path.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include "rv350.h"
#include "rv350_3d_regs.h"
#include "rv350_pixel.h"
#include "rv350_tex.h"
#include "qemu/bswap.h"
#include "qemu/log.h"

#define RV350_FRAGMENT_MAX_TEMPS 64
#define RV350_FRAGMENT_SRC_CONST 0x40u

enum {
    RV350_RGB_MAD = 0,
    RV350_RGB_DP3,
    RV350_RGB_DP4,
    RV350_RGB_D2A,
    RV350_RGB_MIN,
    RV350_RGB_MAX,
    RV350_RGB_CND = 7,
    RV350_RGB_CMP,
    RV350_RGB_FRC,
    RV350_RGB_REPL_ALPHA,
};

enum {
    RV350_A_MAD = 0,
    RV350_A_DP4,
    RV350_A_MIN,
    RV350_A_MAX,
    RV350_A_CND = 5,
    RV350_A_CMP,
    RV350_A_FRC,
    RV350_A_EX2,
    RV350_A_LG2,
    RV350_A_RCP,
    RV350_A_RSQ,
};

static float rv350_fragment_clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static float rv350_fragment_float24(uint32_t v)
{
    uint32_t e = (v >> 16) & 0x7fu;
    uint32_t m = v & 0xffffu;
    float f;

    if (!(v & 0x7fffffu)) {
        return 0.0f;
    }
    f = ldexpf(1.0f + (float)m / 65536.0f, (int)e - 63);
    return (v & (1u << 23)) ? -f : f;
}

static uint8_t rv350_fragment_src(uint32_t addr, unsigned index)
{
    uint32_t field = (addr >> (6u * index)) & 0x3fu;
    uint8_t value = field & 0x1fu;

    return (field & 0x20u) ? (uint8_t)(value | RV350_FRAGMENT_SRC_CONST) :
                             value;
}

static void rv350_fragment_const(const RV350State *s, unsigned index,
                                 float out[4])
{
    unsigned c;

    for (c = 0; c < 4; c++) {
        out[c] = rv350_fragment_float24(s->r3d.pfs_param[index & 31u][c]);
    }
}

static void rv350_fragment_presub(unsigned mode, const float s0[4],
                                  const float s1[4], float out[4])
{
    unsigned c;

    for (c = 0; c < 4; c++) {
        switch (mode) {
        case 0:
            out[c] = 1.0f - 2.0f * s0[c];
            break;
        case 1:
            out[c] = s1[c] - s0[c];
            break;
        case 2:
            out[c] = s1[c] + s0[c];
            break;
        default:
            out[c] = 1.0f - s0[c];
            break;
        }
    }
}

static void rv350_fragment_rgb_arg(uint8_t arg, float rs[3][4],
                                   float as[3][4], const float sp[4],
                                   float out[3])
{
    unsigned sel = arg & 31u;
    unsigned n;

    switch (sel) {
    case 0:
    case 4:
    case 8:
        n = sel / 4u;
        out[0] = rs[n][0];
        out[1] = rs[n][1];
        out[2] = rs[n][2];
        break;
    case 1:
    case 5:
    case 9:
        n = sel / 4u;
        out[0] = out[1] = out[2] = rs[n][0];
        break;
    case 2:
    case 6:
    case 10:
        n = sel / 4u;
        out[0] = out[1] = out[2] = rs[n][1];
        break;
    case 3:
    case 7:
    case 11:
        n = sel / 4u;
        out[0] = out[1] = out[2] = rs[n][2];
        break;
    case 12:
    case 13:
    case 14:
        out[0] = out[1] = out[2] = as[sel - 12u][3];
        break;
    case 15:
        memcpy(out, sp, 3 * sizeof(float));
        break;
    case 16:
    case 17:
    case 18:
    case 19:
        out[0] = out[1] = out[2] = sp[sel - 16u];
        break;
    case 20:
        out[0] = out[1] = out[2] = 0.0f;
        break;
    case 21:
        out[0] = out[1] = out[2] = 1.0f;
        break;
    case 22:
        out[0] = out[1] = out[2] = 0.5f;
        break;
    case 23:
    case 24:
    case 25:
        n = sel - 23u;
        out[0] = rs[n][1];
        out[1] = rs[n][2];
        out[2] = rs[n][0];
        break;
    case 26:
    case 27:
    case 28:
        n = sel - 26u;
        out[0] = rs[n][2];
        out[1] = rs[n][0];
        out[2] = rs[n][1];
        break;
    default:
        n = sel - 29u;
        out[0] = as[n][3];
        out[1] = rs[n][2];
        out[2] = rs[n][1];
        break;
    }
    for (n = 0; n < 3; n++) {
        if (arg & 0x40u) {
            out[n] = fabsf(out[n]);
        }
        if (arg & 0x20u) {
            out[n] = -out[n];
        }
    }
}

static float rv350_fragment_alpha_arg(uint8_t arg, float rs[3][4],
                                      float as[3][4], const float sp[4])
{
    unsigned sel = arg & 31u;
    float v;

    if (sel < 9) {
        v = rs[sel / 3u][sel % 3u];
    } else if (sel < 12) {
        v = as[sel - 9u][3];
    } else if (sel < 16) {
        v = sp[sel - 12u];
    } else if (sel == 16) {
        v = 0.0f;
    } else if (sel == 17) {
        v = 1.0f;
    } else {
        v = 0.5f;
    }
    if (arg & 0x40u) {
        v = fabsf(v);
    }
    return (arg & 0x20u) ? -v : v;
}

static float rv350_fragment_omod(float v, unsigned mode, bool clamp)
{
    static const float scale[8] = {
        1.0f, 2.0f, 4.0f, 8.0f, 0.5f, 0.25f, 0.125f, 1.0f
    };

    v *= scale[mode & 7u];
    return clamp ? rv350_fragment_clamp01(v) : v;
}

static void rv350_fragment_tex(RV350State *s, unsigned inst_index,
                               float temps[RV350_FRAGMENT_MAX_TEMPS][4],
                               bool *discard)
{
    RV3503DState *r = &s->r3d;
    uint32_t inst = r->us_tex_inst[inst_index];
    unsigned src = (inst & 31u) | ((inst & (1u << 19)) ?
                                   RV350_FRAGMENT_SRC_CONST : 0);
    unsigned dst = (inst >> 6) & 31u;
    unsigned unit = (inst >> 11) & 15u;
    unsigned op = (inst >> 15) & 7u;
    unsigned descriptor;
    float coord[4];
    float result[4];

    if (src & RV350_FRAGMENT_SRC_CONST) {
        rv350_fragment_const(s, src & 31u, coord);
    } else {
        memcpy(coord, temps[src & 31u], sizeof(coord));
    }

    if (op == 0) {
        return;
    }
    if (op == 2) {
        *discard = coord[0] < 0.0f || coord[1] < 0.0f ||
                   coord[2] < 0.0f || coord[3] < 0.0f;
        return;
    }
    if (op != 1 && op != 3 && op != 4) {
        r->unsupported++;
        qemu_log_mask(LOG_UNIMP,
                      "rv350-us: unsupported texture opcode %u\n", op);
        return;
    }
    if (op == 3 && coord[3] != 0.0f) {
        coord[0] /= coord[3];
        coord[1] /= coord[3];
        coord[2] /= coord[3];
    }
    /* TX_FILTER0[31:28] identifies the shader sampler for each descriptor. */
    for (descriptor = 0; descriptor < RV350_3D_MAX_TEXTURE_UNITS;
         descriptor++) {
        if ((r->tx_enable & (1u << descriptor)) &&
            (r->tx_filter0[descriptor] >> 28) == unit) {
            break;
        }
    }
    if (descriptor == RV350_3D_MAX_TEXTURE_UNITS) {
        r->unsupported++;
        return;
    }
    if (!rv350_tex_sample_lod(s, descriptor, coord,
                              op == 4 ? coord[3] : 0.0f,
                              result)) {
        r->unsupported++;
        return;
    }
    memcpy(temps[dst], result, sizeof(result));
}

static void rv350_fragment_alu(RV350State *s, unsigned index,
                               float temps[RV350_FRAGMENT_MAX_TEMPS][4],
                               RV3503DFragmentOutput *out)
{
    RV3503DState *r = &s->r3d;
    uint32_t rgb_addr = r->us_alu_rgb_addr[index];
    uint32_t alpha_addr = r->us_alu_alpha_addr[index];
    uint32_t rgb_inst = r->us_alu_rgb_inst[index];
    uint32_t alpha_inst = r->us_alu_alpha_inst[index];
    float rs[3][4], as[3][4], spr[4], spa[4], ra[3][3], aa[3];
    float result_rgb[3], result_alpha;
    float dot3, dot4;
    unsigned j, c;
    unsigned rgb_op = (rgb_inst >> 23) & 15u;
    unsigned alpha_op = (alpha_inst >> 23) & 15u;

    if (rgb_op > RV350_RGB_REPL_ALPHA || rgb_op == 6u ||
        alpha_op > RV350_A_RSQ || alpha_op == 4u) {
        r->unsupported++;
        qemu_log_mask(LOG_UNIMP,
                      "rv350-us: unsupported ALU opcodes rgb=%u alpha=%u\n",
                      rgb_op, alpha_op);
        return;
    }

    for (j = 0; j < 3; j++) {
        uint8_t s_rgb = rv350_fragment_src(rgb_addr, j);
        uint8_t s_alpha = rv350_fragment_src(alpha_addr, j);

        if (s_rgb & RV350_FRAGMENT_SRC_CONST) {
            rv350_fragment_const(s, s_rgb & 31u, rs[j]);
        } else {
            memcpy(rs[j], temps[s_rgb & 31u], sizeof(rs[j]));
        }
        if (s_alpha & RV350_FRAGMENT_SRC_CONST) {
            rv350_fragment_const(s, s_alpha & 31u, as[j]);
        } else {
            memcpy(as[j], temps[s_alpha & 31u], sizeof(as[j]));
        }
    }

    rv350_fragment_presub((rgb_inst >> 21) & 3u, rs[0], rs[1], spr);
    rv350_fragment_presub((alpha_inst >> 21) & 3u, as[0], as[1], spa);
    for (j = 0; j < 3; j++) {
        rv350_fragment_rgb_arg((rgb_inst >> (7 * j)) & 0x7fu,
                               rs, as, spr, ra[j]);
        aa[j] = rv350_fragment_alpha_arg((alpha_inst >> (7 * j)) & 0x7fu,
                                         rs, as, spa);
    }

    dot3 = ra[0][0] * ra[1][0] + ra[0][1] * ra[1][1] +
           ra[0][2] * ra[1][2];
    dot4 = dot3 + aa[0] * aa[1];

    switch ((alpha_inst >> 23) & 15u) {
    case RV350_A_DP4:
        result_alpha = ((rgb_inst >> 23) & 15u) == RV350_RGB_DP3 ?
                       dot3 : dot4;
        break;
    case RV350_A_MIN:
        result_alpha = fminf(aa[0], aa[1]);
        break;
    case RV350_A_MAX:
        result_alpha = fmaxf(aa[0], aa[1]);
        break;
    case RV350_A_CND:
        result_alpha = aa[2] > 0.5f ? aa[0] : aa[1];
        break;
    case RV350_A_CMP:
        result_alpha = aa[2] >= 0.0f ? aa[0] : aa[1];
        break;
    case RV350_A_FRC:
        result_alpha = aa[0] - floorf(aa[0]);
        break;
    case RV350_A_EX2:
        result_alpha = exp2f(aa[0]);
        break;
    case RV350_A_LG2:
        result_alpha = log2f(aa[0]);
        break;
    case RV350_A_RCP:
        result_alpha = 1.0f / aa[0];
        break;
    case RV350_A_RSQ:
        result_alpha = 1.0f / sqrtf(fabsf(aa[0]));
        break;
    default:
        result_alpha = aa[0] * aa[1] + aa[2];
        break;
    }
    result_alpha = rv350_fragment_omod(result_alpha,
                                       (alpha_inst >> 27) & 7u,
                                       !!(alpha_inst & (1u << 30)));

    for (c = 0; c < 3; c++) {
        switch ((rgb_inst >> 23) & 15u) {
        case RV350_RGB_DP3:
            result_rgb[c] = dot3;
            break;
        case RV350_RGB_DP4:
            result_rgb[c] = dot4;
            break;
        case RV350_RGB_D2A:
            result_rgb[c] = ra[0][0] * ra[1][0] + ra[0][1] * ra[1][1] +
                            ra[2][0];
            break;
        case RV350_RGB_MIN:
            result_rgb[c] = fminf(ra[0][c], ra[1][c]);
            break;
        case RV350_RGB_MAX:
            result_rgb[c] = fmaxf(ra[0][c], ra[1][c]);
            break;
        case RV350_RGB_CND:
            result_rgb[c] = ra[2][c] > 0.5f ? ra[0][c] : ra[1][c];
            break;
        case RV350_RGB_CMP:
            result_rgb[c] = ra[2][c] >= 0.0f ? ra[0][c] : ra[1][c];
            break;
        case RV350_RGB_FRC:
            result_rgb[c] = ra[0][c] - floorf(ra[0][c]);
            break;
        case RV350_RGB_REPL_ALPHA:
            result_rgb[c] = result_alpha;
            break;
        default:
            result_rgb[c] = ra[0][c] * ra[1][c] + ra[2][c];
            break;
        }
        if (((rgb_inst >> 23) & 15u) != RV350_RGB_REPL_ALPHA) {
            result_rgb[c] = rv350_fragment_omod(result_rgb[c],
                                                (rgb_inst >> 27) & 7u,
                                                !!(rgb_inst & (1u << 30)));
        }
    }

    if (rgb_addr & (7u << 26)) {
        for (c = 0; c < 3; c++) {
            if (rgb_addr & (1u << (26 + c))) {
                out->color[c] = result_rgb[c];
            }
        }
    }
    if (alpha_addr & (1u << 24)) {
        out->color[3] = result_alpha;
    }
    if (alpha_addr & (1u << 27)) {
        out->depth = result_alpha;
        out->depth_written = true;
    }

    if (rgb_addr & (7u << 23)) {
        for (c = 0; c < 3; c++) {
            if (rgb_addr & (1u << (23 + c))) {
                temps[(rgb_addr >> 18) & 31u][c] = result_rgb[c];
            }
        }
    }
    if (alpha_addr & (1u << 23)) {
        temps[(alpha_addr >> 18) & 31u][3] = result_alpha;
    }
}

static const float rv350_fragment_zero_color[4];

static void rv350_fragment_rs(const RV3503DState *r,
                              const RV3503DFragmentInput *in,
                              float temps[RV350_FRAGMENT_MAX_TEMPS][4])
{
    float comps[64];
    float colors[4][4];
    unsigned ncomp = 0, ncolor = 0;
    unsigned count = (r->rs_inst_count & 0xfu) + 1u;
    unsigned c, i, t;

    for (t = 0; t < 8; t++) {
        for (i = 0; i < in->tex_count[t] && ncomp < 64; i++) {
            comps[ncomp++] = in->tex[t][i];
        }
    }
    for (c = 0; c < in->color_count && c < 4; c++) {
        memcpy(colors[ncolor++], in->color[c], sizeof(colors[0]));
    }

    for (i = 0; i < count && i < 8; i++) {
        uint32_t inst = r->rs_inst[i];

        if (inst & (1u << 3)) {
            uint32_t ip = r->rs_ip[inst & 7u];
            unsigned ptr = ip & 63u;
            float *dst = temps[(inst >> 6) & 31u];

            for (c = 0; c < 4; c++) {
                unsigned sel = (ip >> (13 + 3 * c)) & 7u;

                dst[c] = sel < 4 && ptr + sel < ncomp ? comps[ptr + sel] :
                         (sel == 5 ? 1.0f : 0.0f);
            }
        }
        if (inst & (1u << 14)) {
            uint32_t ip = r->rs_ip[(inst >> 11) & 7u];
            unsigned ptr = (ip >> 6) & 7u;
            unsigned fmt = (ip >> 9) & 15u;
            const float *src = ptr < ncolor ? colors[ptr] :
                               rv350_fragment_zero_color;
            float *dst = temps[(inst >> 17) & 31u];

            switch (fmt) {
            case 1:
                dst[0] = src[0];
                dst[1] = src[1];
                dst[2] = src[2];
                dst[3] = 0.0f;
                break;
            case 2:
                dst[0] = src[0];
                dst[1] = src[1];
                dst[2] = src[2];
                dst[3] = 1.0f;
                break;
            case 4:
                dst[0] = dst[1] = dst[2] = 0.0f;
                dst[3] = src[3];
                break;
            case 6:
                dst[0] = dst[1] = dst[2] = 0.0f;
                dst[3] = 1.0f;
                break;
            case 8:
                dst[0] = dst[1] = dst[2] = 1.0f;
                dst[3] = src[3];
                break;
            case 9:
                dst[0] = dst[1] = dst[2] = 1.0f;
                dst[3] = 0.0f;
                break;
            case 10:
                dst[0] = dst[1] = dst[2] = dst[3] = 1.0f;
                break;
            default:
                memcpy(dst, src, sizeof(colors[0]));
                break;
            }
        }
    }
}

void rv350_fragment_run(RV350State *s, const RV3503DFragmentInput *in,
                        RV3503DFragmentOutput *out)
{
    RV3503DState *r = &s->r3d;
    float temps[RV350_FRAGMENT_MAX_TEMPS][4];
    unsigned last_node, node;
    unsigned alu_start, alu_count, tex_start, tex_count;
    unsigned i;

    memset(out, 0, sizeof(*out));
    memcpy(out->color, in->color[0], sizeof(out->color));
    out->depth = 0.0f;

    if (!r->us_program_loaded) {
        if (in->tex_count[0] && (r->tx_enable & 1u)) {
            float tex[4];

            if (rv350_tex_sample(s, 0, in->tex[0], tex)) {
                for (i = 0; i < 4; i++) {
                    out->color[i] *= tex[i];
                }
            }
        }
        return;
    }

    last_node = r->us_config & RV350_3D_US_CONFIG_LAST_NODE_MASK;
    memset(temps, 0, sizeof(temps));
    if (r->rs_program_loaded) {
        rv350_fragment_rs(r, in, temps);
    } else {
        memcpy(temps[0], in->color[0], sizeof(temps[0]));
        memcpy(temps[1], in->tex[0], sizeof(temps[1]));
    }

    for (node = 0; node <= last_node; node++) {
        uint32_t code = r->us_code_addr[3 - last_node + node];
        bool has_tex = node > 0 ||
                       (r->us_config & RV350_3D_US_CONFIG_FIRST_NODE_TEX);

        alu_start = (r->us_code_offset & 63u) + (code & 63u);
        alu_count = ((code >> 6) & 63u) + 1u;
        tex_start = ((r->us_code_offset >> 13) & 31u) +
                    ((code >> 12) & 31u);
        tex_count = has_tex ? ((code >> 17) & 31u) + 1u : 0u;

        if ((tex_count && (tex_start > RV350_3D_MAX_US_TEX ||
                           tex_count > RV350_3D_MAX_US_TEX - tex_start)) ||
            alu_start > RV350_3D_MAX_US_ALU ||
            alu_count > RV350_3D_MAX_US_ALU - alu_start) {
            r->unsupported++;
            qemu_log_mask(LOG_UNIMP,
                          "rv350-us: node %u exceeds instruction limits\n",
                          node);
            return;
        }

        for (i = 0; i < tex_count; i++) {
            rv350_fragment_tex(s, tex_start + i, temps, &out->discard);
            if (out->discard) {
                return;
            }
        }
        for (i = 0; i < alu_count; i++) {
            rv350_fragment_alu(s, alu_start + i, temps, out);
        }
    }
}

static bool rv350_pixel_target(RV350State *s, unsigned target,
                               uint32_t *base, uint32_t *pitch,
                               uint32_t *format, unsigned *bpp, bool *tiled)
{
    RV3503DState *r = &s->r3d;
    uint32_t pitchreg = r->colorpitch[target];
    uint32_t pitch_pixels;

    *format = (pitchreg >> RV350_3D_COLOR_FORMAT_SHIFT) &
              RV350_3D_COLOR_FORMAT_MASK;
    *base = r->coloroffset[target] & ~31u;
    /* Bits 13:1 already give the pixel stride with bit 0 cleared. */
    pitch_pixels = pitchreg & RV350_3D_COLORPITCH_MASK;

    switch (*format) {
    case RV350_3D_CF_ARGB1555:
    case RV350_3D_CF_RGB565:
    case RV350_3D_CF_ARGB4444:
        *bpp = 2;
        break;
    case RV350_3D_CF_ARGB8888:
        *bpp = 4;
        break;
    default:
        return false;
    }
    *pitch = pitch_pixels * *bpp;
    if (!*pitch) {
        return false;
    }
    if (tiled) {
        *tiled = !!(pitchreg & RV350_3D_COLOR_TILE_ENABLE);
    }
    return true;
}

static uint64_t rv350_pixel_addr(uint64_t base, uint32_t pitch,
                                 unsigned bpp, bool tiled, bool micro,
                                 int x, int y)
{
    return base + rv350_tiled_offset(pitch, bpp, tiled, micro, x, y);
}

bool rv350_pixel_rt_supported(RV350State *s)
{
    uint32_t base, pitch, format;
    unsigned bpp;

    return rv350_pixel_target(s, 0, &base, &pitch, &format, &bpp, NULL);
}

bool rv350_pixel_rt_info(RV350State *s, uint32_t *base, uint32_t *pitch,
                         uint32_t *format, unsigned *bpp)
{
    return rv350_pixel_target(s, 0, base, pitch, format, bpp, NULL);
}

static void rv350_pixel_unpack(unsigned format, const uint8_t *raw,
                               float out[4])
{
    uint32_t value = 0;

    memcpy(&value, raw, format == RV350_3D_CF_ARGB8888 ? 4 : 2);
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
    switch (format) {
    case RV350_3D_CF_ARGB1555:
        out[2] = (value & 0x1fu) / 31.0f;
        out[1] = ((value >> 5) & 0x1fu) / 31.0f;
        out[0] = ((value >> 10) & 0x1fu) / 31.0f;
        out[3] = (value >> 15) & 1u;
        break;
    case RV350_3D_CF_RGB565:
        out[2] = (value & 0x1fu) / 31.0f;
        out[1] = ((value >> 5) & 0x3fu) / 63.0f;
        out[0] = ((value >> 11) & 0x1fu) / 31.0f;
        break;
    case RV350_3D_CF_ARGB4444:
        out[2] = (value & 0xfu) / 15.0f;
        out[1] = ((value >> 4) & 0xfu) / 15.0f;
        out[0] = ((value >> 8) & 0xfu) / 15.0f;
        out[3] = ((value >> 12) & 0xfu) / 15.0f;
        break;
    default:
        out[2] = raw[0] / 255.0f;
        out[1] = raw[1] / 255.0f;
        out[0] = raw[2] / 255.0f;
        out[3] = raw[3] / 255.0f;
        break;
    }
}

static uint32_t rv350_pixel_quant(float v, unsigned bits)
{
    return (uint32_t)(rv350_fragment_clamp01(v) * (float)((1u << bits) - 1u) +
                      0.5f);
}

static void rv350_pixel_pack(unsigned format, const float *rgba,
                             uint8_t mask, const uint8_t *old, uint8_t *raw)
{
    float src[4];
    uint32_t value = 0;

    rv350_pixel_unpack(format, old, src);
    if (mask & 1u) {
        src[2] = rgba[2];
    }
    if (mask & 2u) {
        src[1] = rgba[1];
    }
    if (mask & 4u) {
        src[0] = rgba[0];
    }
    if (mask & 8u) {
        src[3] = rgba[3];
    }

    switch (format) {
    case RV350_3D_CF_ARGB1555:
        value = rv350_pixel_quant(src[2], 5) |
                (rv350_pixel_quant(src[1], 5) << 5) |
                (rv350_pixel_quant(src[0], 5) << 10) |
                (rv350_pixel_quant(src[3], 1) << 15);
        memcpy(raw, &value, 2);
        break;
    case RV350_3D_CF_RGB565:
        value = rv350_pixel_quant(src[2], 5) |
                (rv350_pixel_quant(src[1], 6) << 5) |
                (rv350_pixel_quant(src[0], 5) << 11);
        memcpy(raw, &value, 2);
        break;
    case RV350_3D_CF_ARGB4444:
        value = rv350_pixel_quant(src[2], 4) |
                (rv350_pixel_quant(src[1], 4) << 4) |
                (rv350_pixel_quant(src[0], 4) << 8) |
                (rv350_pixel_quant(src[3], 4) << 12);
        memcpy(raw, &value, 2);
        break;
    default:
        raw[0] = rv350_pixel_quant(src[2], 8);
        raw[1] = rv350_pixel_quant(src[1], 8);
        raw[2] = rv350_pixel_quant(src[0], 8);
        raw[3] = rv350_pixel_quant(src[3], 8);
        break;
    }
}

static bool rv350_pixel_compare(unsigned func, float a, float b)
{
    switch (func & 7u) {
    case 0:
        return false;
    case 1:
        return a < b;
    case 2:
        return a <= b;
    case 3:
        return a == b;
    case 4:
        return a >= b;
    case 5:
        return a > b;
    case 6:
        return a != b;
    default:
        return true;
    }
}

static uint8_t rv350_pixel_stencil_op(unsigned op, uint8_t value,
                                      uint8_t ref)
{
    switch (op & 7u) {
    case 1:
        return 0;
    case 2:
        return ref;
    case 3:
        return value == 255 ? 255 : value + 1;
    case 4:
        return value == 0 ? 0 : value - 1;
    case 5:
        return (uint8_t)~value;
    case 6:
        return value + 1;
    case 7:
        return value - 1;
    default:
        return value;
    }
}

static bool rv350_pixel_depth_stencil(RV350State *s, int x, int y, float z,
                                      bool front)
{
    RV3503DState *r = &s->r3d;
    bool zen = r->zb_cntl & RV350_3D_ZB_Z_ENABLE;
    bool zwrite = r->zb_cntl & RV350_3D_ZB_Z_WRITE_ENABLE;
    bool sten = r->zb_cntl & RV350_3D_ZB_STENCIL_ENABLE;
    uint32_t format = r->zb_format & 0xfu;
    uint32_t pitch = r->zb_depthpitch & 0x3ffcu;
    uint64_t base = r->zb_depthoffset & ~31u;
    unsigned bpp;
    uint32_t zmax, stored = 0, zvalue, stored_z, new_value;
    uint8_t stencil = 0, ref, mask, write_mask;
    bool pass_z = true, pass_s = true;
    unsigned shift;
    uint64_t addr;

    if (!zen && !sten) {
        return true;
    }
    if (!pitch || !base) {
        return true;
    }
    if (format == RV350_3D_ZB_FORMAT_16Z) {
        bpp = 2;
        zmax = 0xffffu;
    } else if (format == RV350_3D_ZB_FORMAT_24Z8S) {
        bpp = 4;
        zmax = 0xffffffu;
    } else {
        return false;
    }

    if (r->zb_bw_cntl & RV350_3D_ZB_CB_CLEAR) {
        uint32_t clear = cpu_to_le32(r->zb_depthclearvalue);

        /* ZB_CB_CLEAR borrows the Z unit to clear a color-buffer region. */
        addr = base + rv350_tiled_offset(pitch * bpp, bpp,
                                        !!(r->zb_depthpitch & (1u << 16)),
                                        !!(r->zb_depthpitch & (1u << 17)),
                                        x, y);
        return rv350_gpu_write(s, addr, &clear, bpp) == 0;
    }

    addr = base + ((uint64_t)y * pitch + (uint64_t)x) * bpp;
    if (rv350_gpu_read(s, addr, &stored, bpp) != 0) {
        return false;
    }

    zvalue = (uint32_t)(rv350_fragment_clamp01(z) * zmax + 0.5f);
    if (format == RV350_3D_ZB_FORMAT_24Z8S) {
        stored_z = stored >> 8;
        stencil = stored & 0xffu;
    } else {
        stored_z = stored & 0xffffu;
    }

    ref = r->zb_stencilrefmask & 0xffu;
    mask = (r->zb_stencilrefmask >> 8) & 0xffu;
    write_mask = (r->zb_stencilrefmask >> 16) & 0xffu;
    shift = (front || !(r->zb_cntl & RV350_3D_ZB_STENCIL_FRONT_BACK)) ?
            3u : 15u;

    if (sten && format == RV350_3D_ZB_FORMAT_24Z8S) {
        pass_s = rv350_pixel_compare((r->zb_zstencilcntl >> shift) & 7u,
                                     ref & mask, stencil & mask);
    }
    if (zen) {
        pass_z = rv350_pixel_compare(r->zb_zstencilcntl & 7u,
                                     (float)zvalue, (float)stored_z);
    }

    if (sten && format == RV350_3D_ZB_FORMAT_24Z8S) {
        unsigned op = !pass_s ? (r->zb_zstencilcntl >> (shift + 3)) & 7u :
                      pass_z ? (r->zb_zstencilcntl >> (shift + 6)) & 7u :
                      (r->zb_zstencilcntl >> (shift + 9)) & 7u;
        uint8_t next = rv350_pixel_stencil_op(op, stencil, ref);

        stencil = (stencil & ~write_mask) | (next & write_mask);
    }
    if (pass_s && pass_z && zen && zwrite) {
        stored_z = zvalue;
    }

    new_value = format == RV350_3D_ZB_FORMAT_24Z8S ?
                (stored_z << 8) | stencil : stored_z;
    if (new_value != stored) {
        if (rv350_gpu_write(s, addr, &new_value, bpp) != 0) {
            return false;
        }
    }
    return pass_s && pass_z;
}

static float rv350_pixel_blend_factor(unsigned factor, unsigned channel,
                                      const float src[4], const float dst[4],
                                      const float constant[4])
{
    switch (factor) {
    case RV350_3D_BLEND_ZERO:
        return 0.0f;
    case RV350_3D_BLEND_ONE:
        return 1.0f;
    case RV350_3D_BLEND_SRC_COLOR:
        return src[channel];
    case RV350_3D_BLEND_ONE_MINUS_SRC_COLOR:
        return 1.0f - src[channel];
    case RV350_3D_BLEND_DST_COLOR:
        return dst[channel];
    case RV350_3D_BLEND_ONE_MINUS_DST_COLOR:
        return 1.0f - dst[channel];
    case RV350_3D_BLEND_SRC_ALPHA:
        return src[3];
    case RV350_3D_BLEND_ONE_MINUS_SRC_ALPHA:
        return 1.0f - src[3];
    case RV350_3D_BLEND_DST_ALPHA:
        return dst[3];
    case RV350_3D_BLEND_ONE_MINUS_DST_ALPHA:
        return 1.0f - dst[3];
    case RV350_3D_BLEND_SRC_ALPHA_SATURATE:
        return channel == 3 ? 1.0f : fminf(src[3], 1.0f - dst[3]);
    case RV350_3D_BLEND_CONST_COLOR:
        return constant[channel];
    case RV350_3D_BLEND_ONE_MINUS_CONST_COLOR:
        return 1.0f - constant[channel];
    case RV350_3D_BLEND_CONST_ALPHA:
        return constant[3];
    case RV350_3D_BLEND_ONE_MINUS_CONST_ALPHA:
        return 1.0f - constant[3];
    default:
        return 1.0f;
    }
}

static float rv350_pixel_combine(unsigned func, float src, float dst)
{
    float value;

    switch (func & 7u) {
    case 2:
    case 3:
        value = src - dst;
        break;
    case 4:
        value = fminf(src, dst);
        break;
    case 5:
        value = fmaxf(src, dst);
        break;
    case 6:
    case 7:
        value = dst - src;
        break;
    default:
        value = src + dst;
        break;
    }
    return (func & 1u) ? value : rv350_fragment_clamp01(value);
}

bool rv350_pixel_write(RV350State *s, int x, int y, const float rgba[4],
                       float z, bool front)
{
    RV3503DState *r = &s->r3d;
    uint32_t base, pitch, format, addr;
    unsigned bpp;
    bool tiled;
    uint8_t old[4] = { 0 };
    uint8_t raw[4] = { 0 };
    uint8_t mask = r->rb3d_color_channel_mask & 0xfu;
    float src[4], dst[4], result[4], constant[4];
    uint32_t color_constant = r->rb3d_blend_color;
    uint64_t address;
    unsigned c;

    if (!rv350_pixel_target(s, 0, &base, &pitch, &format, &bpp, &tiled)) {
        r->unsupported++;
        return false;
    }
    if (!mask) {
        return false;
    }

    if (r->sc_cliprect_rule != 0xffffu) {
        unsigned inside = 0, i;
        unsigned bias = (r->gb_tile_config & RV350_3D_GB_SUBPIXEL_1_16) ?
                        1088 : RV350_3D_SCISSOR_BIAS;

        for (i = 0; i < 4; i++) {
            uint32_t tl = r->sc_cliprect[2 * i];
            uint32_t br = r->sc_cliprect[2 * i + 1];
            unsigned bx = x + bias, by = y + bias;

            if (bx >= (tl & 0x1fffu) && bx <= (br & 0x1fffu) &&
                by >= ((tl >> 13) & 0x1fffu) &&
                by <= ((br >> 13) & 0x1fffu)) {
                inside |= 1u << i;
            }
        }
        if (!(r->sc_cliprect_rule & (1u << inside))) {
            return false;
        }
    }
    if ((r->alpha_test & (1u << 11)) &&
        !rv350_pixel_compare((r->alpha_test >> 8) & 7u,
                             rv350_fragment_clamp01(rgba[3]),
                             (r->alpha_test & 0xffu) / 255.0f)) {
        return false;
    }
    if (!rv350_pixel_depth_stencil(s, x, y, z, front)) {
        return false;
    }

    for (c = 0; c < 4; c++) {
        src[c] = rv350_fragment_clamp01(rgba[c]);
    }
    address = rv350_pixel_addr(base, pitch, bpp, tiled,
                               r->colorpitch[0] &
                               RV350_3D_COLOR_MICROTILE_ENABLE, x, y);
    if (address > UINT32_MAX) {
        return false;
    }
    addr = address;
    if (rv350_gpu_read(s, addr, old, bpp) != 0) {
        return false;
    }
    rv350_pixel_unpack(format, old, dst);

    constant[0] = ((color_constant >> 16) & 0xffu) / 255.0f;
    constant[1] = ((color_constant >> 8) & 0xffu) / 255.0f;
    constant[2] = (color_constant & 0xffu) / 255.0f;
    constant[3] = ((color_constant >> 24) & 0xffu) / 255.0f;

    if (r->rb3d_cblend & RV350_3D_BLEND_ENABLE) {
        unsigned fcn = (r->rb3d_cblend >> RV350_3D_BLEND_FCN_SHIFT) &
                       RV350_3D_BLEND_FCN_MASK;
        unsigned src_factor = (r->rb3d_cblend >> RV350_3D_BLEND_SRC_SHIFT) &
                              RV350_3D_BLEND_FACTOR_MASK;
        unsigned dst_factor = (r->rb3d_cblend >> RV350_3D_BLEND_DST_SHIFT) &
                              RV350_3D_BLEND_FACTOR_MASK;

        for (c = 0; c < 4; c++) {
            float sf, df;

            if (c == 3 &&
                (r->rb3d_cblend & RV350_3D_BLEND_SEPARATE_ALPHA)) {
                fcn = (r->rb3d_ablend >> RV350_3D_BLEND_FCN_SHIFT) &
                      RV350_3D_BLEND_FCN_MASK;
                src_factor = (r->rb3d_ablend >> RV350_3D_BLEND_SRC_SHIFT) &
                             RV350_3D_BLEND_FACTOR_MASK;
                dst_factor = (r->rb3d_ablend >> RV350_3D_BLEND_DST_SHIFT) &
                             RV350_3D_BLEND_FACTOR_MASK;
            }
            sf = rv350_pixel_blend_factor(src_factor, c, src, dst, constant);
            df = rv350_pixel_blend_factor(dst_factor, c, src, dst, constant);

            result[c] = rv350_pixel_combine(fcn, src[c] * sf, dst[c] * df);
        }
    } else {
        memcpy(result, src, sizeof(result));
    }

    rv350_pixel_pack(format, result, mask, old, raw);
    if (rv350_gpu_write(s, addr, raw, bpp) != 0) {
        return false;
    }
    r->pixels++;
    return true;
}
