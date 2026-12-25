/*
 * ATI RV350 vertex fetch, vertex program and viewport foundation.
 *
 * The fetch and program encodings follow Mesa's r300 vertex-program emitter
 * and the R300_VAP_* definitions in Linux r300_reg.h.  Unsupported data types
 * and opcodes are rejected rather than approximated.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include "rv350.h"
#include "rv350_3d_regs.h"
#include "rv350_vertex.h"
#include "qemu/log.h"

#define RV350_PVS_CONST_START 512u

typedef struct RV350PVSRegs {
    float temp[RV350_3D_MAX_TEMPS][4];
    float alt[RV350_3D_MAX_TEMPS][4];
    float in[RV350_3D_MAX_INPUTS][4];
    float out[RV350_3D_MAX_OUTPUTS][4];
    int a0[4];
} RV350PVSRegs;

static float rv350_vertex_float(uint32_t value)
{
    float f;

    memcpy(&f, &value, sizeof(f));
    return f;
}

static float rv350_vertex_half(uint16_t h)
{
    unsigned sign = (h >> 15) & 1u;
    unsigned exp = (h >> 10) & 0x1fu;
    unsigned mant = h & 0x3ffu;
    float value;

    if (exp == 0) {
        value = ldexpf((float)mant, -24);
    } else if (exp == 31) {
        value = mant ? NAN : INFINITY;
    } else {
        value = ldexpf((float)(mant | 0x400u), (int)exp - 25);
    }
    return sign ? -value : value;
}

static unsigned rv350_vertex_type_bytes(unsigned type)
{
    switch (type) {
    case RV350_3D_DT_FLOAT_1:
        return 4;
    case RV350_3D_DT_FLOAT_2:
        return 8;
    case RV350_3D_DT_FLOAT_3:
        return 12;
    case RV350_3D_DT_FLOAT_4:
        return 16;
    case RV350_3D_DT_BYTE:
    case RV350_3D_DT_D3DCOLOR:
    case RV350_3D_DT_SHORT_2:
    case RV350_3D_DT_FLT16_2:
        return 4;
    case RV350_3D_DT_SHORT_4:
    case RV350_3D_DT_FLT16_4:
        return 8;
    default:
        return 0;
    }
}

static float rv350_vertex_norm8(uint8_t value, bool is_signed, bool normalize)
{
    if (is_signed) {
        float f = (float)(int8_t)value;

        return normalize ? (f < -127.0f ? -1.0f : f / 127.0f) : f;
    }
    return normalize ? (float)value / 255.0f : (float)value;
}

static float rv350_vertex_norm16(uint16_t value, bool is_signed, bool normalize)
{
    if (is_signed) {
        float f = (float)(int16_t)value;

        return normalize ? (f < -32767.0f ? -1.0f : f / 32767.0f) : f;
    }
    return normalize ? (float)value / 65535.0f : (float)value;
}

static bool rv350_vertex_decode(unsigned type, bool is_signed, bool normalize,
                                const uint8_t *raw, float out[4])
{
    unsigned i;

    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;

    switch (type) {
    case RV350_3D_DT_FLOAT_1:
    case RV350_3D_DT_FLOAT_2:
    case RV350_3D_DT_FLOAT_3:
    case RV350_3D_DT_FLOAT_4:
        for (i = 0; i <= type; i++) {
            uint32_t value;

            memcpy(&value, raw + i * 4u, sizeof(value));
            out[i] = rv350_vertex_float(value);
        }
        return true;
    case RV350_3D_DT_BYTE:
        for (i = 0; i < 4; i++) {
            out[i] = rv350_vertex_norm8(raw[i], is_signed, normalize);
        }
        return true;
    case RV350_3D_DT_D3DCOLOR:
        out[0] = raw[2] / 255.0f;
        out[1] = raw[1] / 255.0f;
        out[2] = raw[0] / 255.0f;
        out[3] = raw[3] / 255.0f;
        return true;
    case RV350_3D_DT_SHORT_2:
    case RV350_3D_DT_SHORT_4:
        for (i = 0; i < (type == RV350_3D_DT_SHORT_2 ? 2u : 4u); i++) {
            uint16_t value;

            memcpy(&value, raw + i * 2u, sizeof(value));
            out[i] = rv350_vertex_norm16(value, is_signed, normalize);
        }
        return true;
    case RV350_3D_DT_FLT16_2:
    case RV350_3D_DT_FLT16_4:
        for (i = 0; i < (type == RV350_3D_DT_FLT16_2 ? 2u : 4u); i++) {
            uint16_t value;

            memcpy(&value, raw + i * 2u, sizeof(value));
            out[i] = rv350_vertex_half(value);
        }
        return true;
    default:
        return false;
    }
}

static void rv350_vertex_swizzle(float dst[4], const float src[4],
                                 uint32_t ext)
{
    unsigned c;
    bool identity = ext == 0;

    for (c = 0; c < 4; c++) {
        if (!identity && !(ext & (1u << (12 + c)))) {
            continue;
        }
        if (identity) {
            dst[c] = src[c];
        } else {
            unsigned sel = (ext >> (3 * c)) & 7u;
            float value = 0.0f;

            if (sel < 4) {
                value = src[sel];
            } else if (sel == 5) {
                value = 1.0f;
            }
            dst[c] = value;
        }
    }
}

static void rv350_pvs_source(const RV350State *s, const RV3503DVertexSetup *vs,
                             const RV350PVSRegs *regs, uint32_t word,
                             float out[4])
{
    const RV3503DState *r = &s->r3d;
    unsigned type = word & 3u;
    unsigned index = (word >> 5) & 0xffu;
    unsigned c;
    float value[4], constant[4];

    if (word & (1u << 4)) {
        index = (index + (unsigned)regs->a0[(word >> 29) & 3u]) & 0x3ffu;
    }

    switch (type) {
    case 1:
        memcpy(value, regs->in[index & 31u], sizeof(value));
        break;
    case 2: {
        uint32_t vector = RV350_PVS_CONST_START + vs->const_base + index;

        if (vector >= RV350_3D_MAX_PVS_VECTORS) {
            memset(constant, 0, sizeof(constant));
        } else {
            for (c = 0; c < 4; c++) {
                constant[c] = rv350_vertex_float(r->vap_pvs[vector][c]);
            }
        }
        memcpy(value, constant, sizeof(value));
        break;
    }
    case 3:
        memcpy(value, regs->alt[index & 127u], sizeof(value));
        break;
    default:
        memcpy(value, regs->temp[index & 127u], sizeof(value));
        break;
    }

    for (c = 0; c < 4; c++) {
        unsigned sel = (word >> (13 + 3 * c)) & 7u;
        float v = sel < 4 ? value[sel] : (sel == 5 ? 1.0f : 0.0f);

        if (word & (1u << 3)) {
            v = fabsf(v);
        }
        if (word & (1u << (25 + c))) {
            v = -v;
        }
        out[c] = v;
    }
}

static void rv350_pvs_run(RV350State *s, const RV3503DVertexSetup *vs,
                          RV350PVSRegs *regs)
{
    RV3503DState *r = &s->r3d;
    uint32_t pc;

    if (vs->pvs_last < vs->pvs_first ||
        vs->pvs_last >= RV350_3D_MAX_PVS_OPCODES) {
        return;
    }

    for (pc = vs->pvs_first; pc <= vs->pvs_last; pc++) {
        const uint32_t *code = r->vap_pvs[pc];
        uint32_t d0 = code[0];
        uint32_t op = d0 & 0x3fu;
        uint32_t dtype = (d0 >> 8) & 0xfu;
        uint32_t doffset = (d0 >> 13) & 0x7fu;
        uint32_t write_mask = (d0 >> 20) & 0xfu;
        bool math = (d0 >> 6) & 1u;
        bool macro = (d0 >> 7) & 1u;
        bool sat = math ? (d0 >> 25) & 1u : (d0 >> 24) & 1u;
        float a[4], b[4], c[4], result[4] = { 0, 0, 0, 0 };
        float *dst;
        unsigned i;

        rv350_pvs_source(s, vs, regs, code[1], a);
        rv350_pvs_source(s, vs, regs, code[2], b);
        rv350_pvs_source(s, vs, regs, code[3], c);

        if (macro) {
            for (i = 0; i < 4; i++) {
                result[i] = (op == 1 ? 2.0f : 1.0f) * a[i] * b[i] + c[i];
            }
        } else if (math) {
            float x = a[0];
            float y = 0.0f;

            switch (op) {
            case 1:
                y = exp2f(floorf(x));
                result[0] = y;
                result[1] = x - floorf(x);
                result[2] = exp2f(x);
                result[3] = 1.0f;
                break;
            case 2:
                y = log2f(fabsf(x));
                result[0] = floorf(y);
                result[1] = fabsf(x) / exp2f(floorf(y));
                result[2] = y;
                result[3] = 1.0f;
                break;
            case 3:
                y = expf(x);
                break;
            case 5:
            case 13:
            case 14:
            case 15:
                y = powf(x, c[0]);
                break;
            case 6:
            case 7:
            case 19:
                y = 1.0f / x;
                break;
            case 8:
            case 9:
            case 20:
                y = 1.0f / sqrtf(fabsf(x));
                break;
            case 10:
                y = x * c[0];
                break;
            case 11:
                y = exp2f(x);
                break;
            case 12:
            case 18:
                y = log2f(fabsf(x));
                break;
            case 16:
                y = sinf(x);
                break;
            case 17:
                y = cosf(x);
                break;
            default:
                r->unsupported++;
                qemu_log_mask(LOG_UNIMP,
                              "rv350-pvs: unsupported math opcode %u\n", op);
                break;
            }
            if (op >= 3 && op != 1 && op != 2) {
                for (i = 0; i < 4; i++) {
                    result[i] = y;
                }
            }
        } else {
            for (i = 0; i < 4; i++) {
                switch (op) {
                case 2:
                    result[i] = a[i] * b[i];
                    break;
                case 3:
                    result[i] = a[i] + b[i];
                    break;
                case 4:
                    result[i] = a[i] * b[i] + c[i];
                    break;
                case 6:
                    result[i] = a[i] - floorf(a[i]);
                    break;
                case 7:
                    result[i] = fmaxf(a[i], b[i]);
                    break;
                case 8:
                    result[i] = fminf(a[i], b[i]);
                    break;
                case 9:
                    result[i] = a[i] >= b[i] ? 1.0f : 0.0f;
                    break;
                case 10:
                    result[i] = a[i] < b[i] ? 1.0f : 0.0f;
                    break;
                case 11:
                    result[i] = 2.0f * a[i] * b[i] + c[i];
                    break;
                case 12:
                    result[i] = fminf(fmaxf(a[i] * b[i], -1.0f), 1.0f);
                    break;
                case 13:
                    result[i] = floorf(a[i]);
                    break;
                case 14:
                    result[i] = floorf(a[i] + 0.5f);
                    break;
                case 23:
                    result[i] = a[i] == 0.0f ? b[i] : c[i];
                    break;
                case 24:
                    result[i] = a[i] > 0.0f ? b[i] : c[i];
                    break;
                case 25:
                    result[i] = a[i] >= 0.0f ? b[i] : c[i];
                    break;
                case 26:
                    result[i] = a[i] > b[i] ? 1.0f : 0.0f;
                    break;
                case 27:
                    result[i] = a[i] == b[i] ? 1.0f : 0.0f;
                    break;
                case 28:
                    result[i] = a[i] != b[i] ? 1.0f : 0.0f;
                    break;
                default:
                    r->unsupported++;
                    qemu_log_mask(LOG_UNIMP,
                                  "rv350-pvs: unsupported opcode %u\n", op);
                    break;
                }
            }
            if (op == 1) {
                float dot = a[0] * b[0] + a[1] * b[1] +
                            a[2] * b[2] + a[3] * b[3];

                for (i = 0; i < 4; i++) {
                    result[i] = dot;
                }
            }
        }

        if (sat) {
            for (i = 0; i < 4; i++) {
                result[i] = fminf(fmaxf(result[i], 0.0f), 1.0f);
            }
        }

        switch (dtype) {
        case 0:
            dst = regs->temp[doffset & 127u];
            break;
        case 1:
            for (i = 0; i < 4; i++) {
                if (write_mask & (1u << i)) {
                    regs->a0[i] = (int)result[i];
                }
            }
            continue;
        case 2:
        case 3:
            dst = regs->out[doffset & 31u];
            if (dtype == 3) {
                for (i = 0; i < 4; i++) {
                    result[i] = result[0];
                }
            }
            break;
        case 4:
            dst = regs->alt[doffset & 127u];
            break;
        case 5:
            dst = regs->in[doffset & 31u];
            break;
        default:
            continue;
        }

        for (i = 0; i < 4; i++) {
            if (write_mask & (1u << i)) {
                dst[i] = result[i];
            }
        }
    }
}

void rv350_vertex_setup(RV350State *s, RV3503DVertexSetup *vs)
{
    RV3503DState *r = &s->r3d;
    unsigned i;

    memset(vs, 0, sizeof(*vs));
    vs->tcl = !(r->vap_cntl_status & RV350_3D_VAP_TCL_BYPASS);
    for (i = 0; i < RV350_3D_MAX_VARRAYS; i++) {
        uint32_t word = r->vap_prog_stream_cntl[i / 2u];

        vs->stream[i] = (i & 1u) ? word >> 16 : word & 0xffffu;
        word = r->vap_prog_stream_cntl_ext[i / 2u];
        vs->ext[i] = (i & 1u) ? word >> 16 : word & 0xffffu;
        vs->nstreams = i + 1;
        if (vs->stream[i] & RV350_3D_STREAM_LAST_VEC) {
            break;
        }
    }
    vs->pvs_first = r->vap_pvs_code_cntl & 0x3ffu;
    vs->pvs_last = (r->vap_pvs_code_cntl >> 20) & 0x3ffu;
    vs->const_base = r->vap_pvs_const_cntl & 0xffffu;
}

static bool rv350_vertex_program_present(const RV3503DState *r)
{
    uint32_t first, last, pc;
    unsigned i;

    if (!r->vap_pvs_code_cntl) {
        return false;
    }
    first = r->vap_pvs_code_cntl & 0x3ffu;
    last = (r->vap_pvs_code_cntl >> 20) & 0x3ffu;
    if (last < first || last >= RV350_3D_MAX_PVS_OPCODES) {
        return false;
    }
    for (pc = first; pc <= last; pc++) {
        for (i = 0; i < 4; i++) {
            if (r->vap_pvs[pc][i]) {
                return true;
            }
        }
    }
    return false;
}

bool rv350_vertex_fetch(RV350State *s, const RV3503DVertexSetup *vs,
                        uint32_t index, const uint32_t *imm,
                        uint32_t imm_dwords, RV3503DVertex *out)
{
    RV3503DState *r = &s->r3d;
    float slots[RV350_3D_MAX_INPUTS][4];
    RV350PVSRegs regs;
    uint32_t imm_offset = 0;
    unsigned array = 0, array_offset = 0;
    uint32_t fmt0 = r->vap_output_vtx_fmt[0];
    uint32_t fmt1 = r->vap_output_vtx_fmt[1];
    unsigned i, sindex;

    memset(slots, 0, sizeof(slots));
    for (i = 0; i < RV350_3D_MAX_INPUTS; i++) {
        slots[i][3] = 1.0f;
    }
    memset(&regs, 0, sizeof(regs));
    for (i = 0; i < RV350_3D_MAX_INPUTS; i++) {
        regs.in[i][3] = 1.0f;
    }

    for (sindex = 0; sindex < vs->nstreams; sindex++) {
        uint32_t header = vs->stream[sindex];
        unsigned type = RV350_3D_STREAM_TYPE(header);
        unsigned dest = RV350_3D_STREAM_DEST(header);
        unsigned bytes = rv350_vertex_type_bytes(type);
        uint8_t raw[32] = { 0 };
        float value[4];

        if (!bytes || dest >= RV350_3D_MAX_INPUTS) {
            return false;
        }

        if (imm) {
            if (imm_offset + bytes > imm_dwords * 4u) {
                return false;
            }
            memcpy(raw, (const uint8_t *)imm + imm_offset, bytes);
            imm_offset += bytes;
        } else {
            uint64_t addr;

            if (array >= r->varray_count ||
                array_offset + bytes > r->varray[array].size_dw * 4u) {
                return false;
            }
            addr = (uint64_t)r->varray[array].addr + array_offset +
                   (uint64_t)index * r->varray[array].stride_dw * 4u;
            if (rv350_gpu_read(s, addr, raw, bytes) != 0) {
                return false;
            }
            array_offset += bytes + ((header >> 4) & 0xfu) * 4u;
            if (array_offset >= r->varray[array].size_dw * 4u) {
                array++;
                array_offset = 0;
            }
        }

        if (!rv350_vertex_decode(type, !!(header & RV350_3D_STREAM_SIGNED),
                                 !!(header & RV350_3D_STREAM_NORMALIZE),
                                 raw, value)) {
            return false;
        }
        rv350_vertex_swizzle(slots[dest], value, vs->ext[sindex]);
    }

    memset(out, 0, sizeof(*out));
    if (!vs->tcl) {
        memcpy(out->pos, slots[0], sizeof(out->pos));
        out->psize = slots[15][0];
        for (i = 0; i < RV350_3D_MAX_COLORS; i++) {
            memcpy(out->color[i], slots[2 + i], sizeof(out->color[i]));
        }
        for (i = 0; i < RV350_3D_MAX_TEXCOORD; i++) {
            memcpy(out->tex[i], slots[6 + i], sizeof(out->tex[i]));
        }
        return true;
    }

    if (!rv350_vertex_program_present(r)) {
        r->unsupported++;
        qemu_log_mask(LOG_UNIMP,
                      "rv350-3d: TCL enabled without a vertex program\n");
        return false;
    }

    for (i = 0; i < RV350_3D_MAX_INPUTS; i++) {
        memcpy(regs.in[i], slots[i], sizeof(regs.in[i]));
    }
    rv350_pvs_run(s, vs, &regs);

    memcpy(out->pos, regs.out[0], sizeof(out->pos));
    i = 1;
    if (fmt0 & RV350_3D_VTX_FMT_PSIZE_PRESENT) {
        out->psize = regs.out[i++ & 31u][0];
    }
    for (unsigned c = 0; c < RV350_3D_MAX_COLORS; c++) {
        if (fmt0 & (RV350_3D_VTX_FMT_COLOR_0_PRESENT << c)) {
            memcpy(out->color[c], regs.out[i++ & 31u], sizeof(out->color[c]));
        }
    }
    for (unsigned t = 0; t < RV350_3D_MAX_TEXCOORD; t++) {
        if (RV350_3D_VTX_FMT_TEX_COUNT(fmt1, t)) {
            memcpy(out->tex[t], regs.out[i++ & 31u], sizeof(out->tex[t]));
        }
    }
    return true;
}

void rv350_vertex_viewport(RV350State *s, RV3503DVertex *v)
{
    RV3503DState *r = &s->r3d;
    float w = v->pos[3];
    float inv_w = w != 0.0f ? 1.0f / w : 0.0f;

    if (!(r->vap_vte_cntl & RV350_3D_VTX_XY_FMT)) {
        v->pos[0] *= inv_w;
        v->pos[1] *= inv_w;
        if (!(r->vap_vte_cntl & RV350_3D_VTX_Z_FMT)) {
            v->pos[2] *= inv_w;
        }
        v->rhw = inv_w;
    } else {
        v->rhw = w;
    }

    if (r->vap_vte_cntl & RV350_3D_VTE_X_SCALE_ENA) {
        v->pos[0] *= rv350_vertex_float(r->vport_scale[0]);
    }
    if (r->vap_vte_cntl & RV350_3D_VTE_X_OFFSET_ENA) {
        v->pos[0] += rv350_vertex_float(r->vport_offset[0]);
    }
    if (r->vap_vte_cntl & RV350_3D_VTE_Y_SCALE_ENA) {
        v->pos[1] *= rv350_vertex_float(r->vport_scale[1]);
    }
    if (r->vap_vte_cntl & RV350_3D_VTE_Y_OFFSET_ENA) {
        v->pos[1] += rv350_vertex_float(r->vport_offset[1]);
    }
    if (r->vap_vte_cntl & RV350_3D_VTE_Z_SCALE_ENA) {
        v->pos[2] *= rv350_vertex_float(r->vport_scale[2]);
    }
    if (r->vap_vte_cntl & RV350_3D_VTE_Z_OFFSET_ENA) {
        v->pos[2] += rv350_vertex_float(r->vport_offset[2]);
    }
}
