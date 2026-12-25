/*
 * ATI RV350 3D engine.
 *
 * The hardware blocks are kept separate from the software reference path:
 * vertex fetch/program/VTE, texture sampling, fragment processing and
 * per-pixel operations live in rv350_vertex.c, rv350_tex.c and rv350_pixel.c.
 * This file implements primitive assembly, triangle setup and the register
 * side effects that connect those blocks.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include "rv350.h"
#include "rv350_3d_regs.h"
#include "rv350_3d.h"
#include "rv350_vertex.h"
#include "rv350_tex.h"
#include "rv350_pixel.h"
#include "qemu/log.h"

#define RV350_3D_MAX_TRIANGLES 2048

static bool rv350_3d_in_range(uint32_t addr, uint32_t base, unsigned count)
{
    return addr >= base && addr < base + count * 4u;
}

static bool rv350_3d_scissor(RV350State *s, int *minx, int *miny,
                             int *maxx, int *maxy)
{
    RV3503DState *r = &s->r3d;
    int x0, y0, x1, y1;
    int bias = (r->gb_tile_config & RV350_3D_GB_SUBPIXEL_1_16) ?
               1088 : RV350_3D_SCISSOR_BIAS;

    if (!r->sc_scissors_tl && !r->sc_scissors_br) {
        return false;
    }
    x0 = (r->sc_scissors_tl & RV350_3D_SCISSOR_COORD_MASK) -
         bias;
    y0 = ((r->sc_scissors_tl >> 13) & RV350_3D_SCISSOR_COORD_MASK) -
          bias;
    x1 = (r->sc_scissors_br & RV350_3D_SCISSOR_COORD_MASK) -
         bias;
    y1 = ((r->sc_scissors_br >> 13) & RV350_3D_SCISSOR_COORD_MASK) -
          bias;

    *minx = MAX(0, MIN(x0, x1));
    *miny = MAX(0, MIN(y0, y1));
    *maxx = MAX(x0, x1);
    *maxy = MAX(y0, y1);
    return true;
}

static float rv350_3d_edge(const RV3503DVertex *a, const RV3503DVertex *b,
                           float x, float y)
{
    return (b->pos[0] - a->pos[0]) * (y - a->pos[1]) -
           (b->pos[1] - a->pos[1]) * (x - a->pos[0]);
}

static float rv350_3d_interp(float w0, float w1, float w2,
                             const RV3503DVertex *v0,
                             const RV3503DVertex *v1,
                             const RV3503DVertex *v2,
                             const float a0, const float a1, const float a2)
{
    float invw = w0 * v0->rhw + w1 * v1->rhw + w2 * v2->rhw;

    if (fabsf(invw) > 0.000001f) {
        return (w0 * a0 * v0->rhw + w1 * a1 * v1->rhw +
                w2 * a2 * v2->rhw) / invw;
    }
    return w0 * a0 + w1 * a1 + w2 * a2;
}

static void rv350_3d_lerp(const RV3503DVertex *a, const RV3503DVertex *b,
                          float t, RV3503DVertex *out)
{
    unsigned c, i;

    for (i = 0; i < 4; i++) {
        out->pos[i] = a->pos[i] + (b->pos[i] - a->pos[i]) * t;
    }
    out->psize = a->psize + (b->psize - a->psize) * t;
    for (c = 0; c < RV350_3D_MAX_COLORS; c++) {
        for (i = 0; i < 4; i++) {
            out->color[c][i] = a->color[c][i] +
                               (b->color[c][i] - a->color[c][i]) * t;
        }
    }
    for (c = 0; c < RV350_3D_MAX_TEXCOORD; c++) {
        for (i = 0; i < 4; i++) {
            out->tex[c][i] = a->tex[c][i] +
                             (b->tex[c][i] - a->tex[c][i]) * t;
        }
    }
    out->rhw = 0.0f;
}

static float rv350_3d_clip_distance(const RV3503DVertex *v,
                                    bool w_plane, bool dx_clip)
{
    const float epsilon = 0.0001f;

    if (w_plane) {
        return v->pos[3] - epsilon;
    }
    return dx_clip ? v->pos[2] : v->pos[2] + v->pos[3];
}

static unsigned rv350_3d_clip_plane(const RV3503DVertex *in, unsigned count,
                                    bool w_plane, bool dx_clip,
                                    RV3503DVertex out[5])
{
    unsigned i, n = 0;

    for (i = 0; i < count; i++) {
        const RV3503DVertex *a = &in[i];
        const RV3503DVertex *b = &in[(i + 1) % count];
        float da = rv350_3d_clip_distance(a, w_plane, dx_clip);
        float db = rv350_3d_clip_distance(b, w_plane, dx_clip);
        bool a_in = da >= 0.0f;
        bool b_in = db >= 0.0f;

        if (a_in) {
            out[n++] = *a;
        }
        if (a_in != b_in) {
            float t = da / (da - db);

            rv350_3d_lerp(a, b, t, &out[n++]);
        }
    }
    return n;
}

static unsigned rv350_3d_clip_triangle(const RV3503DVertex *v0,
                                       const RV3503DVertex *v1,
                                       const RV3503DVertex *v2,
                                       bool dx_clip, RV3503DVertex out[5])
{
    RV3503DVertex poly[3];
    RV3503DVertex tmp[5];
    unsigned count;

    poly[0] = *v0;
    poly[1] = *v1;
    poly[2] = *v2;
    count = rv350_3d_clip_plane(poly, 3, true, dx_clip, tmp);
    if (count < 3) {
        return 0;
    }
    return rv350_3d_clip_plane(tmp, count, false, dx_clip, out);
}

static bool rv350_3d_raster_triangle(RV350State *s, const RV3503DVertex *v0,
                                     const RV3503DVertex *v1,
                                     const RV3503DVertex *v2)
{
    RV3503DState *r = &s->r3d;
    RV3503DFragmentInput input;
    RV3503DFragmentOutput output;
    uint32_t base, pitch, format;
    unsigned bpp;
    float area, inv;
    int x0, y0, x1, y1, minx, miny, maxx, maxy, x, y;
    int sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0;
    bool have_scissor;
    bool flat, front;
    bool sample_logged = false;
    unsigned written = 0;
    unsigned c, t;

    if (!rv350_pixel_rt_info(s, &base, &pitch, &format, &bpp)) {
        r->unsupported++;
        return false;
    }
    if (!isfinite(v0->pos[0]) || !isfinite(v0->pos[1]) ||
        !isfinite(v1->pos[0]) || !isfinite(v1->pos[1]) ||
        !isfinite(v2->pos[0]) || !isfinite(v2->pos[1])) {
        r->unsupported++;
        return false;
    }

    area = rv350_3d_edge(v0, v1, v2->pos[0], v2->pos[1]);
    if (fabsf(area) < 0.000001f) {
        return false;
    }
    front = (r->su_cull_mode & RV350_3D_FRONT_FACE_CW) ?
            area > 0.0f : area < 0.0f;
    if ((front && (r->su_cull_mode & RV350_3D_CULL_FRONT)) ||
        (!front && (r->su_cull_mode & RV350_3D_CULL_BACK))) {
        return false;
    }
    flat = r->shade_model == RV350_3D_RE_SHADE_MODEL_FLAT;
    inv = 1.0f / area;

    x0 = (int)floorf(fminf(v0->pos[0], fminf(v1->pos[0], v2->pos[0])));
    y0 = (int)floorf(fminf(v0->pos[1], fminf(v1->pos[1], v2->pos[1])));
    x1 = (int)ceilf(fmaxf(v0->pos[0], fmaxf(v1->pos[0], v2->pos[0])));
    y1 = (int)ceilf(fmaxf(v0->pos[1], fmaxf(v1->pos[1], v2->pos[1])));
    minx = MAX(x0, 0);
    miny = MAX(y0, 0);
    maxx = MIN(x1, (int)(pitch / bpp) - 1);
    maxy = MIN(y1, 4095);

    have_scissor = rv350_3d_scissor(s, &sx0, &sy0, &sx1, &sy1);
    if (have_scissor) {
        minx = MAX(minx, sx0);
        miny = MAX(miny, sy0);
        maxx = MIN(maxx, sx1);
        maxy = MIN(maxy, sy1);
    }
    if (minx > maxx || miny > maxy) {
        return false;
    }

    input.color_count = 0;
    memset(input.tex_count, 0, sizeof(input.tex_count));
    for (c = 0; c < RV350_3D_MAX_COLORS; c++) {
        if (r->vap_output_vtx_fmt[0] &
            (RV350_3D_VTX_FMT_COLOR_0_PRESENT << c)) {
            input.color_count++;
        }
    }
    for (t = 0; t < RV350_3D_MAX_TEXCOORD; t++) {
        input.tex_count[t] = RV350_3D_VTX_FMT_TEX_COUNT(
            r->vap_output_vtx_fmt[1], t);
    }

    for (y = miny; y <= maxy; y++) {
        for (x = minx; x <= maxx; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = rv350_3d_edge(v1, v2, px, py) * inv;
            float w1 = rv350_3d_edge(v2, v0, px, py) * inv;
            float w2 = rv350_3d_edge(v0, v1, px, py) * inv;
            float z;

            if (w0 < -0.000001f || w1 < -0.000001f ||
                w2 < -0.000001f) {
                continue;
            }

            for (c = 0; c < RV350_3D_MAX_COLORS; c++) {
                for (t = 0; t < 4; t++) {
                    input.color[c][t] = flat ? v2->color[c][t] :
                        rv350_3d_interp(w0, w1, w2, v0, v1, v2,
                                        v0->color[c][t], v1->color[c][t],
                                        v2->color[c][t]);
                }
            }
            for (t = 0; t < RV350_3D_MAX_TEXCOORD; t++) {
                for (c = 0; c < 4; c++) {
                    input.tex[t][c] = flat ? v2->tex[t][c] :
                        rv350_3d_interp(w0, w1, w2, v0, v1, v2,
                                        v0->tex[t][c], v1->tex[t][c],
                                        v2->tex[t][c]);
                }
            }
            z = rv350_3d_interp(w0, w1, w2, v0, v1, v2,
                                v0->pos[2], v1->pos[2], v2->pos[2]);

            rv350_fragment_run(s, &input, &output);
            if (s->debug && !sample_logged) {
                qemu_log_mask(LOG_UNIMP, "rv350-3d-fragment: xy=%d,%d "
                              "color=%g,%g,%g,%g discard=%u "
                              "zb=%08x alpha=%08x clip=%04x\n",
                              x, y, output.color[0], output.color[1],
                              output.color[2], output.color[3], output.discard,
                              r->zb_cntl, r->alpha_test, r->sc_cliprect_rule);
                sample_logged = true;
            }
            if (output.discard) {
                continue;
            }
            if (output.depth_written) {
                z = output.depth;
            }
            if (rv350_pixel_write(s, x, y, output.color, z, front)) {
                written++;
            }
        }
    }

    if (s->debug) {
        qemu_log_mask(LOG_UNIMP, "rv350-3d-triangle: box=%d,%d-%d,%d "
                      "written=%u\n", minx, miny, maxx, maxy, written);
    }
    r->triangles++;
    return written != 0;
}

static bool rv350_3d_raster_point(RV350State *s, const RV3503DVertex *v)
{
    RV3503DState *r = &s->r3d;
    RV3503DFragmentInput input;
    RV3503DFragmentOutput output;
    uint32_t base, pitch, format;
    unsigned bpp;
    int minx, miny, maxx, maxy, x, y;
    int sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0;
    bool have_scissor;
    float psize_x, psize_y;
    float radius_scale = (r->gb_tile_config & RV350_3D_GB_SUBPIXEL_1_16) ?
                         8.0f : 6.0f;
    unsigned written = 0;
    unsigned c, t;

    if (!rv350_pixel_rt_info(s, &base, &pitch, &format, &bpp)) {
        r->unsupported++;
        qemu_log_mask(LOG_UNIMP, "rv350-3d-point: invalid target\n");
        return false;
    }
    if (!isfinite(v->pos[0]) || !isfinite(v->pos[1]) ||
        !isfinite(v->psize)) {
        r->unsupported++;
        qemu_log_mask(LOG_GUEST_ERROR, "rv350-3d-point: non-finite vertex\n");
        return false;
    }

    psize_x = v->psize;
    psize_y = v->psize;
    if (!(psize_x > 0.0f)) {
        psize_x = ((r->re_pointsize >> RV350_3D_POINTSIZE_X_SHIFT) &
                   RV350_3D_POINTSIZE_MASK) / radius_scale;
        psize_y = ((r->re_pointsize >> RV350_3D_POINTSIZE_Y_SHIFT) &
                   RV350_3D_POINTSIZE_MASK) / radius_scale;
    }
    if (!(psize_x > 0.0f)) {
        uint32_t max_size = (r->re_point_minmax >>
                             RV350_3D_POINT_MAX_SHIFT) &
                            RV350_3D_POINTSIZE_MASK;

        psize_x = psize_y = max_size / radius_scale;
    }
    if (!(psize_x > 0.0f) || !(psize_y > 0.0f)) {
        return false;
    }
    /* Keep the expanded point finite before converting to integer bounds. */
    psize_x = MIN(psize_x, 32768.0f);
    psize_y = MIN(psize_y, 32768.0f);

    minx = (int)ceilf(v->pos[0] - psize_x * 0.5f);
    miny = (int)ceilf(v->pos[1] - psize_y * 0.5f);
    maxx = (int)floorf(v->pos[0] + psize_x * 0.5f - 0.0001f);
    maxy = (int)floorf(v->pos[1] + psize_y * 0.5f - 0.0001f);
    minx = MAX(minx, 0);
    miny = MAX(miny, 0);
    maxx = MIN(maxx, (int)(pitch / bpp) - 1);
    maxy = MIN(maxy, 4095);

    have_scissor = rv350_3d_scissor(s, &sx0, &sy0, &sx1, &sy1);
    if (have_scissor) {
        minx = MAX(minx, sx0);
        miny = MAX(miny, sy0);
        maxx = MIN(maxx, sx1);
        maxy = MIN(maxy, sy1);
    }
    if (minx > maxx || miny > maxy) {
        return false;
    }

    input.color_count = 0;
    memset(input.tex_count, 0, sizeof(input.tex_count));
    for (c = 0; c < RV350_3D_MAX_COLORS; c++) {
        if (r->vap_output_vtx_fmt[0] &
            (RV350_3D_VTX_FMT_COLOR_0_PRESENT << c)) {
            input.color_count++;
        }
    }
    for (t = 0; t < RV350_3D_MAX_TEXCOORD; t++) {
        input.tex_count[t] = RV350_3D_VTX_FMT_TEX_COUNT(
            r->vap_output_vtx_fmt[1], t);
    }
    for (c = 0; c < RV350_3D_MAX_COLORS; c++) {
        memcpy(input.color[c], v->color[c], sizeof(input.color[c]));
    }
    for (t = 0; t < RV350_3D_MAX_TEXCOORD; t++) {
        memcpy(input.tex[t], v->tex[t], sizeof(input.tex[t]));
    }

    for (y = miny; y <= maxy; y++) {
        for (x = minx; x <= maxx; x++) {
            if (r->gb_enable & RV350_3D_GB_POINT_STUFF_ENABLE) {
                float u = (x + 0.5f - (v->pos[0] - psize_x * 0.5f)) /
                          psize_x;
                float w = (y + 0.5f - (v->pos[1] - psize_y * 0.5f)) /
                          psize_y;
                float st[4];

                memcpy(st, r->ga_point_tex, sizeof(st));
                for (t = 0; t < RV350_3D_MAX_TEXCOORD; t++) {
                    if ((r->gb_enable >> (16 + 2 * t)) & 3u) {
                        unsigned source = (r->gb_enable >> (16 + 2 * t)) & 3u;

                        input.tex_count[t] = source == 2 ? 3 : 2;
                        input.tex[t][0] = st[0] + (st[2] - st[0]) * u;
                        input.tex[t][1] = st[3] + (st[1] - st[3]) * w;
                        input.tex[t][2] = 0.0f;
                        input.tex[t][3] = 1.0f;
                    }
                }
            }
            rv350_fragment_run(s, &input, &output);
            if (output.discard) {
                continue;
            }
            if (rv350_pixel_write(s, x, y, output.color, v->pos[2], true)) {
                written++;
            }
        }
    }

    if (s->debug) {
        qemu_log_mask(LOG_UNIMP, "rv350-3d-point: pos=%f,%f psize=%f "
                      "reg=%08x gb=%08x box=%d,%d-%d,%d written=%u\n",
                      v->pos[0], v->pos[1], v->psize, r->re_pointsize,
                      r->gb_enable, minx, miny, maxx, maxy, written);
    }
    return written != 0;
}

static void rv350_3d_triangle(RV350State *s, const RV3503DVertex *v0,
                              const RV3503DVertex *v1,
                              const RV3503DVertex *v2)
{
    RV3503DState *r = &s->r3d;
    RV3503DVertex clipped[5];
    RV3503DVertex screen[3];
    unsigned i, count;

    if (!(r->vap_vte_cntl & RV350_3D_VTX_XY_FMT)) {
        count = rv350_3d_clip_triangle(v0, v1, v2,
                                       !!(r->vap_cntl &
                                          RV350_3D_DX_CLIP_SPACE_DEF),
                                       clipped);
        if (count < 3) {
            return;
        }
        for (i = 0; i < count; i++) {
            rv350_vertex_viewport(s, &clipped[i]);
        }
        for (i = 1; i + 1 < count; i++) {
            rv350_3d_raster_triangle(s, &clipped[0], &clipped[i],
                                     &clipped[i + 1]);
        }
        return;
    }

    screen[0] = *v0;
    screen[1] = *v1;
    screen[2] = *v2;
    for (i = 0; i < 3; i++) {
        rv350_vertex_viewport(s, &screen[i]);
    }
    rv350_3d_raster_triangle(s, &screen[0], &screen[1], &screen[2]);
}

static bool rv350_3d_check_state(RV350State *s, uint32_t prim)
{
    RV3503DState *r = &s->r3d;
    uint32_t vtx_dwords = r->vap_vtx_size & 0x7fu;
    unsigned min_dwords = 1u;

    if (!(r->vap_output_vtx_fmt[0] & RV350_3D_VTX_FMT_POS_PRESENT)) {
        r->unsupported++;
        return false;
    }
    if (!r->vap_vtx_size || vtx_dwords < min_dwords) {
        r->unsupported++;
        return false;
    }
    if (!(r->vap_cntl_status & RV350_3D_VAP_TCL_BYPASS) &&
        !r->vap_pvs_code_cntl) {
        r->unsupported++;
        qemu_log_mask(LOG_UNIMP,
                      "rv350-3d: TCL enabled without a vertex program\n");
        return false;
    }
    return true;
}

static void rv350_3d_emit_triangle(RV350State *s, const RV3503DVertex *a,
                                   const RV3503DVertex *b,
                                   const RV3503DVertex *c)
{
    rv350_3d_triangle(s, a, b, c);
}

static bool rv350_3d_emit_primitive(RV350State *s, uint32_t prim,
                                    const RV3503DVertex *v, uint32_t count)
{
    RV3503DState *r = &s->r3d;
    uint32_t i;

    switch (prim) {
    case RV350_3D_PRIM_POINTS:
        if (!count) {
            return false;
        }
        for (i = 0; i < count; i++) {
            RV3503DVertex point = v[i];

            if (!(r->vap_vte_cntl & RV350_3D_VTX_XY_FMT)) {
                rv350_vertex_viewport(s, &point);
            }
            rv350_3d_raster_point(s, &point);
        }
        return true;
    case RV350_3D_PRIM_TRIANGLES:
        if (count % 3u) {
            return false;
        }
        for (i = 0; i + 2 < count; i += 3) {
            rv350_3d_emit_triangle(s, &v[i], &v[i + 1], &v[i + 2]);
        }
        return true;
    case RV350_3D_PRIM_TRIANGLE_STRIP:
        if (count < 3) {
            return false;
        }
        for (i = 0; i + 2 < count; i++) {
            if (i & 1u) {
                rv350_3d_emit_triangle(s, &v[i + 1], &v[i], &v[i + 2]);
            } else {
                rv350_3d_emit_triangle(s, &v[i], &v[i + 1], &v[i + 2]);
            }
        }
        return true;
    case RV350_3D_PRIM_TRIANGLE_FAN:
    case RV350_3D_PRIM_POLYGON:
        if (count < 3) {
            return false;
        }
        for (i = 1; i + 1 < count; i++) {
            rv350_3d_emit_triangle(s, &v[0], &v[i], &v[i + 1]);
        }
        return true;
    case RV350_3D_PRIM_QUADS:
        if (count < 4 || count % 4u) {
            return false;
        }
        for (i = 0; i < count; i += 4) {
            rv350_3d_emit_triangle(s, &v[i], &v[i + 1], &v[i + 2]);
            rv350_3d_emit_triangle(s, &v[i], &v[i + 2], &v[i + 3]);
        }
        return true;
    case RV350_3D_PRIM_QUAD_STRIP:
        if (count < 4 || (count & 1u)) {
            return false;
        }
        for (i = 0; i + 3 < count; i += 2) {
            rv350_3d_emit_triangle(s, &v[i], &v[i + 1], &v[i + 2]);
            rv350_3d_emit_triangle(s, &v[i + 1], &v[i + 3], &v[i + 2]);
        }
        return true;
    default:
        r->unsupported++;
        qemu_log_mask(LOG_UNIMP,
                      "rv350-3d: primitive type %u is not implemented\n",
                      prim);
        return false;
    }
}

static void rv350_3d_run_draw(RV350State *s, uint32_t vf,
                              const uint32_t *indices,
                              const uint32_t *embedded,
                              uint32_t embedded_dwords)
{
    RV3503DState *r = &s->r3d;
    RV3503DVertexSetup setup;
    RV3503DVertex *verts;
    uint32_t count = RV350_3D_VF_COUNT(vf);
    uint32_t prim = RV350_3D_VF_PRIM(vf);
    uint32_t walk = RV350_3D_VF_WALK(vf);
    uint32_t stride = r->vap_vtx_size & 0x7fu;
    uint32_t min_index = r->vap_vf_min_vtx_indx & 0xffffffu;
    uint32_t max_index = r->vap_vf_max_vtx_indx & 0xffffffu;
    uint32_t i;

    if (s->debug) {
        qemu_log_mask(LOG_UNIMP, "rv350-3d-target: t=%" PRId64 " off=%08x "
                      "pitch=%08x vf=%08x\n", qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),
                      r->coloroffset[0], r->colorpitch[0], vf);
    }

    if (!count || count > RV350_3D_MAX_TRIANGLES * 4u) {
        r->unsupported++;
        return;
    }
    if (walk == RV350_3D_WALK_INDICES && indices) {
        /* ok */
    } else if (walk == RV350_3D_WALK_VERTEX_LIST) {
        indices = NULL;
    } else if (walk == RV350_3D_WALK_EMBEDDED && embedded) {
        indices = NULL;
    } else {
        r->unsupported++;
        qemu_log_mask(LOG_UNIMP,
                      "rv350-3d: vertex walk %u is not implemented\n", walk);
        return;
    }
    if (walk == RV350_3D_WALK_EMBEDDED &&
        (uint64_t)count * stride > embedded_dwords) {
        r->unsupported++;
        return;
    }
    if (!rv350_3d_check_state(s, prim)) {
        qemu_log_mask(LOG_UNIMP, "rv350-3d-draw: state check failed prim=%u "
                      "vf=%08x fmt0=%08x vtx=%08x status=%08x\n",
                      prim, vf, r->vap_output_vtx_fmt[0],
                      r->vap_vtx_size, r->vap_cntl_status);
        return;
    }

    rv350_vertex_setup(s, &setup);
    verts = g_new0(RV3503DVertex, count);
    for (i = 0; i < count; i++) {
        uint32_t index = indices ? indices[i] : i;
        const uint32_t *imm = NULL;
        uint32_t imm_dwords = 0;

        if (indices && max_index && index > max_index) {
            index = max_index;
        } else if (indices && index < min_index) {
            index = min_index;
        }
        if (walk == RV350_3D_WALK_EMBEDDED) {
            imm = embedded + (size_t)i * stride;
            imm_dwords = embedded_dwords - i * stride;
        }
        if (!rv350_vertex_fetch(s, &setup, index, imm, imm_dwords, &verts[i])) {
            if (prim == RV350_3D_PRIM_POINTS &&
                walk == RV350_3D_WALK_EMBEDDED &&
                imm && imm_dwords >= 2) {
                memcpy(&verts[i].pos[0], &imm[0], sizeof(float));
                memcpy(&verts[i].pos[1], &imm[1], sizeof(float));
                verts[i].pos[2] = 0.0f;
                verts[i].pos[3] = 1.0f;
                verts[i].rhw = 1.0f;
                continue;
            }
            r->unsupported++;
            qemu_log_mask(LOG_UNIMP, "rv350-3d-draw: vertex fetch failed "
                          "prim=%u index=%u vtx=%08x walk=%u embedded=%u\n",
                          prim, index, r->vap_vtx_size, walk, embedded_dwords);
            g_free(verts);
            return;
        }
    }

    if (s->debug && count == 3) {
        for (i = 0; i < count; i++) {
            qemu_log_mask(LOG_UNIMP, "rv350-3d-vertex: i=%u "
                          "pos=%g,%g,%g,%g color=%g,%g,%g,%g vte=%08x\n",
                          i, verts[i].pos[0], verts[i].pos[1],
                          verts[i].pos[2], verts[i].pos[3],
                          verts[i].color[0][0], verts[i].color[0][1],
                          verts[i].color[0][2], verts[i].color[0][3],
                          r->vap_vte_cntl);
        }
    }
    r->draws++;
    rv350_3d_emit_primitive(s, prim, verts, count);
    g_free(verts);
    rv350_signal_gui_idle(s);
}

static void rv350_3d_finish_indices(RV350State *s)
{
    RV3503DState *r = &s->r3d;
    uint32_t *indices = r->idx_buf;
    uint32_t vf = r->idx_vf_cntl;

    r->idx_pending = false;
    r->idx_buf = NULL;
    if (indices) {
        rv350_3d_run_draw(s, vf, indices, NULL, 0);
    }
    g_free(indices);
}

static void rv350_3d_push_index(RV350State *s, uint32_t value)
{
    RV3503DState *r = &s->r3d;

    if (!r->idx_pending || r->idx_have >= r->idx_total) {
        return;
    }
    if (r->idx_vf_cntl & RV350_3D_VF_INDEX32) {
        r->idx_buf[r->idx_have++] = value;
    } else {
        r->idx_buf[r->idx_have++] = value & 0xffffu;
        if (r->idx_have < r->idx_total) {
            r->idx_buf[r->idx_have++] = value >> 16;
        }
    }
    if (r->idx_have >= r->idx_total) {
        rv350_3d_finish_indices(s);
    }
}

static void rv350_3d_begin_indices(RV350State *s, uint32_t vf,
                                   const uint32_t *inline_data,
                                   uint32_t inline_dwords)
{
    RV3503DState *r = &s->r3d;
    uint32_t count = RV350_3D_VF_COUNT(vf);
    uint32_t i;

    g_free(r->idx_buf);
    r->idx_buf = g_new0(uint32_t, count ? count : 1);
    r->idx_pending = true;
    r->idx_vf_cntl = vf;
    r->idx_total = count;
    r->idx_have = 0;

    if (!count) {
        rv350_3d_finish_indices(s);
        return;
    }
    for (i = 0; i < inline_dwords && r->idx_pending; i++) {
        rv350_3d_push_index(s, inline_data[i]);
    }
}

void rv350_3d_packet3(RV350State *s, uint32_t op,
                      const uint32_t *payload, uint32_t count)
{
    RV3503DState *r = &s->r3d;

    if (!count) {
        return;
    }

    switch (op) {
    case RV350_PM4_3D_LOAD_VBPNTR: {
        unsigned n = payload[0] & 0x1fu;
        unsigned expected = 1 + n + (n + 1u) / 2u;
        unsigned k = 1;
        unsigned i;

        if (count < expected || n > RV350_3D_MAX_VARRAYS) {
            r->unsupported++;
            qemu_log_mask(LOG_GUEST_ERROR,
                          "rv350-3d: invalid LOAD_VBPNTR count %u for %u arrays\n",
                          count, n);
            return;
        }
        r->varray_count = 0;
        for (i = 0; i < n; i += 2) {
            uint32_t word = payload[k++];
            unsigned j;

            for (j = 0; j < 2 && i + j < n; j++) {
                unsigned shift = j * 16;

                r->varray[i + j].size_dw = (word >> shift) & 0x7fu;
                r->varray[i + j].stride_dw =
                    (word >> (shift + 8)) & 0x7fu;
                r->varray[i + j].addr = payload[k++];
                r->varray_count = i + j + 1;
            }
        }
        break;
    }
    case RV350_PM4_3D_DRAW_128:
        switch (RV350_3D_VF_WALK(payload[0])) {
        case RV350_3D_WALK_VERTEX_LIST:
            rv350_3d_run_draw(s, payload[0], NULL, NULL, 0);
            break;
        case RV350_3D_WALK_INDICES:
            rv350_3d_begin_indices(s, payload[0], payload + 1, count - 1u);
            break;
        case RV350_3D_WALK_EMBEDDED:
            rv350_3d_run_draw(s, payload[0], NULL, payload + 1, count - 1u);
            break;
        default:
            r->unsupported++;
            break;
        }
        break;
    case RV350_PM4_3D_DRAW_VBUF_2:
        if (RV350_3D_VF_WALK(payload[0]) != RV350_3D_WALK_VERTEX_LIST) {
            r->unsupported++;
            return;
        }
        rv350_3d_run_draw(s, payload[0], NULL, NULL, 0);
        break;
    case RV350_PM4_3D_DRAW_IMMD_2:
        if (RV350_3D_VF_WALK(payload[0]) != RV350_3D_WALK_EMBEDDED) {
            r->unsupported++;
            return;
        }
        rv350_3d_run_draw(s, payload[0], NULL, payload + 1, count - 1u);
        break;
    case RV350_PM4_3D_DRAW_INDX_2:
        if (RV350_3D_VF_WALK(payload[0]) != RV350_3D_WALK_INDICES) {
            r->unsupported++;
            return;
        }
        rv350_3d_begin_indices(s, payload[0], payload + 1, count - 1u);
        break;
    case RV350_PM4_INDX_BUFFER: {
        uint32_t addr;
        uint32_t ndw;
        uint32_t i;

        if (count < 3 || !r->idx_pending) {
            r->unsupported++;
            return;
        }
        addr = payload[1] & ~3u;
        ndw = payload[2];
        for (i = 0; i < ndw && r->idx_pending; i++) {
            uint32_t value;

            if (rv350_gpu_read(s, (uint64_t)addr + i * 4u,
                               &value, sizeof(value)) != 0) {
                r->unsupported++;
                r->idx_pending = false;
                g_free(r->idx_buf);
                r->idx_buf = NULL;
                return;
            }
            rv350_3d_push_index(s, value);
        }
        break;
    }
    case RV350_PM4_3D_DRAW_VBUF:
        if (count < 2) {
            r->unsupported++;
            return;
        }
        r->vap_vf_cntl = payload[1];
        if (RV350_3D_VF_WALK(payload[1]) != RV350_3D_WALK_VERTEX_LIST) {
            r->unsupported++;
            return;
        }
        rv350_3d_run_draw(s, payload[1], NULL, NULL, 0);
        break;
    case RV350_PM4_3D_DRAW_IMMD:
        if (count < 3) {
            r->unsupported++;
            return;
        }
        r->vap_vf_cntl = payload[1];
        if (RV350_3D_VF_WALK(payload[1]) != RV350_3D_WALK_EMBEDDED) {
            r->unsupported++;
            return;
        }
        rv350_3d_run_draw(s, payload[1], NULL, payload + 2, count - 2u);
        break;
    case RV350_PM4_3D_DRAW_INDX:
        if (count < 2) {
            r->unsupported++;
            return;
        }
        r->vap_vf_cntl = payload[1];
        if (RV350_3D_VF_WALK(payload[1]) != RV350_3D_WALK_INDICES) {
            r->unsupported++;
            return;
        }
        rv350_3d_begin_indices(s, payload[1], payload + 2, count - 2u);
        break;
    default:
        r->unsupported++;
        qemu_log_mask(LOG_UNIMP,
                      "rv350-3d: unsupported packet3 opcode 0x%02x\n", op);
        break;
    }
}

static bool rv350_3d_tx_reg(uint32_t addr, uint32_t *unit)
{
    static const uint32_t base[] = {
        RV350_3D_TX_FILTER0_0,
        RV350_3D_TX_FILTER1_0,
        RV350_3D_TX_SIZE_0,
        RV350_3D_TX_FORMAT_0,
        RV350_3D_TX_PITCH_0,
        RV350_3D_TX_OFFSET_0,
        RV350_3D_TX_BORDER_COLOR_0,
    };
    unsigned i;

    for (i = 0; i < ARRAY_SIZE(base); i++) {
        if (rv350_3d_in_range(addr, base[i], 16)) {
            *unit = (addr - base[i]) / 4u;
            return true;
        }
    }
    return false;
}

bool rv350_3d_is_reg(uint32_t addr)
{
    uint32_t unit;

    if (rv350_3d_tx_reg(addr, &unit)) {
        return true;
    }
    if (addr >= RV350_3D_SE_VPORT_XSCALE &&
        addr <= RV350_3D_SE_VPORT_ZOFFSET) {
        return true;
    }
    if (rv350_3d_in_range(addr, RV350_3D_GA_POINT_S0, 4) ||
        rv350_3d_in_range(addr, RV350_3D_SC_CLIPRECT_TL_0, 8) ||
        rv350_3d_in_range(addr, RV350_3D_VAP_PROG_STREAM_CNTL_0, 8) ||
        rv350_3d_in_range(addr, RV350_3D_VAP_VTX_AOS_ATTR01, 24) ||
        rv350_3d_in_range(addr, RV350_3D_VAP_PROG_STREAM_CNTL_EXT_0, 8) ||
        rv350_3d_in_range(addr, RV350_3D_RB3D_COLOROFFSET0, 4) ||
        rv350_3d_in_range(addr, RV350_3D_RB3D_COLORPITCH0, 4) ||
        rv350_3d_in_range(addr, RV350_3D_RS_IP_0, 8) ||
        rv350_3d_in_range(addr, RV350_3D_RS_INST_0, 8) ||
        rv350_3d_in_range(addr, RV350_3D_US_CODE_ADDR_0, 4) ||
        rv350_3d_in_range(addr, RV350_3D_US_TEX_INST_0, 32) ||
        rv350_3d_in_range(addr, RV350_3D_US_OUT_FMT_0, 4) ||
        rv350_3d_in_range(addr, RV350_3D_US_ALU_RGB_ADDR_0,
                          RV350_3D_MAX_US_ALU) ||
        rv350_3d_in_range(addr, RV350_3D_US_ALU_ALPHA_ADDR_0,
                          RV350_3D_MAX_US_ALU) ||
        rv350_3d_in_range(addr, RV350_3D_US_ALU_RGB_INST_0,
                          RV350_3D_MAX_US_ALU) ||
        rv350_3d_in_range(addr, RV350_3D_US_ALU_ALPHA_INST_0,
                          RV350_3D_MAX_US_ALU) ||
        rv350_3d_in_range(addr, RV350_3D_PFS_PARAM_0,
                          RV350_3D_MAX_PFS_PARAMS * 4)) {
        return true;
    }
    switch (addr) {
    case RV350_3D_VAP_PORT_IDX0:
    case RV350_3D_VAP_CNTL:
    case RV350_3D_VAP_VF_CNTL:
    case RV350_3D_VAP_OUTPUT_VTX_FMT_0:
    case RV350_3D_VAP_OUTPUT_VTX_FMT_1:
    case RV350_3D_VAP_VTE_CNTL:
    case RV350_3D_VAP_VTX_SIZE:
    case RV350_3D_VAP_VTX_NUM_ARRAYS:
    case RV350_3D_VAP_VF_MAX_VTX_INDX:
    case RV350_3D_VAP_VF_MIN_VTX_INDX:
    case RV350_3D_VAP_CNTL_STATUS:
    case RV350_3D_VAP_PVS_UPLOAD_ADDRESS:
    case RV350_3D_VAP_PVS_UPLOAD_DATA:
    case RV350_3D_VAP_PVS_UPLOAD_DATA32:
    case RV350_3D_VAP_PVS_CNTL_1:
    case RV350_3D_VAP_PVS_CNTL_2:
    case RV350_3D_TX_ENABLE:
    case RV350_3D_GB_ENABLE:
    case RV350_3D_GB_TILE_CONFIG:
    case RV350_3D_RE_POINTSIZE:
    case RV350_3D_RE_POINT_MINMAX:
    case RV350_3D_RE_SHADE_MODEL:
    case RV350_3D_SU_CULL_MODE:
    case RV350_3D_RS_COUNT:
    case RV350_3D_RS_INST_COUNT:
    case RV350_3D_SC_SCISSORS_TL:
    case RV350_3D_SC_CLIPRECT_RULE:
    case RV350_3D_SC_SCISSORS_BR:
    case RV350_3D_US_CONFIG:
    case RV350_3D_US_PIXSIZE:
    case RV350_3D_US_CODE_OFFSET:
    case RV350_3D_US_W_FMT:
    case RV350_3D_FG_ALPHA_TEST:
    case RV350_3D_RB3D_CCTL:
    case RV350_3D_RB3D_CBLEND:
    case RV350_3D_RB3D_ABLEND:
    case RV350_3D_RB3D_COLOR_CHANNEL_MASK:
    case RV350_3D_RB3D_BLEND_COLOR:
    case RV350_3D_ZB_CNTL:
    case RV350_3D_ZB_ZSTENCILCNTL:
    case RV350_3D_ZB_STENCILREFMASK:
    case RV350_3D_ZB_FORMAT:
    case RV350_3D_ZB_DEPTHOFFSET:
    case RV350_3D_ZB_DEPTHPITCH:
    case RV350_3D_ZB_DEPTHCLEARVALUE:
    case RV350_3D_ZB_BW_CNTL:
        return true;
    default:
        return false;
    }
}

uint32_t rv350_3d_read(RV350State *s, uint32_t addr)
{
    RV3503DState *r = &s->r3d;
    uint32_t unit;
    unsigned i;

    if (addr == RV350_3D_SC_CLIPRECT_RULE) {
        return r->sc_cliprect_rule;
    }
    if (rv350_3d_in_range(addr, RV350_3D_SC_CLIPRECT_TL_0, 8)) {
        return r->sc_cliprect[(addr - RV350_3D_SC_CLIPRECT_TL_0) / 4];
    }
    if (addr == RV350_3D_GB_TILE_CONFIG) {
        return r->gb_tile_config;
    }
    if (rv350_3d_in_range(addr, RV350_3D_GA_POINT_S0, 4)) {
        return r->ga_point_tex[(addr - RV350_3D_GA_POINT_S0) / 4];
    }
    if (addr == RV350_3D_VAP_VTX_NUM_ARRAYS) {
        return r->vap_vtx_num_arrays;
    }
    if (rv350_3d_in_range(addr, RV350_3D_VAP_VTX_AOS_ATTR01, 24)) {
        return r->vap_vtx_aos[(addr - RV350_3D_VAP_VTX_AOS_ATTR01) / 4];
    }
    if (rv350_3d_tx_reg(addr, &unit)) {
        if (rv350_3d_in_range(addr, RV350_3D_TX_FILTER0_0, 16)) {
            return r->tx_filter0[unit];
        }
        if (rv350_3d_in_range(addr, RV350_3D_TX_FILTER1_0, 16)) {
            return r->tx_filter1[unit];
        }
        if (rv350_3d_in_range(addr, RV350_3D_TX_SIZE_0, 16)) {
            return r->tx_size[unit];
        }
        if (rv350_3d_in_range(addr, RV350_3D_TX_FORMAT_0, 16)) {
            return r->tx_format[unit];
        }
        if (rv350_3d_in_range(addr, RV350_3D_TX_PITCH_0, 16)) {
            return r->tx_pitch[unit];
        }
        if (rv350_3d_in_range(addr, RV350_3D_TX_OFFSET_0, 16)) {
            return r->tx_offset[unit];
        }
        return r->tx_border[unit];
    }
    if (rv350_3d_in_range(addr, RV350_3D_VAP_PROG_STREAM_CNTL_0, 8)) {
        return r->vap_prog_stream_cntl[
            (addr - RV350_3D_VAP_PROG_STREAM_CNTL_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_VAP_PROG_STREAM_CNTL_EXT_0, 8)) {
        return r->vap_prog_stream_cntl_ext[
            (addr - RV350_3D_VAP_PROG_STREAM_CNTL_EXT_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_RB3D_COLOROFFSET0, 4)) {
        return r->coloroffset[(addr - RV350_3D_RB3D_COLOROFFSET0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_RB3D_COLORPITCH0, 4)) {
        return r->colorpitch[(addr - RV350_3D_RB3D_COLORPITCH0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_RS_IP_0, 8)) {
        return r->rs_ip[(addr - RV350_3D_RS_IP_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_RS_INST_0, 8)) {
        return r->rs_inst[(addr - RV350_3D_RS_INST_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_CODE_ADDR_0, 4)) {
        return r->us_code_addr[(addr - RV350_3D_US_CODE_ADDR_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_TEX_INST_0, 32)) {
        return r->us_tex_inst[(addr - RV350_3D_US_TEX_INST_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_OUT_FMT_0, 4)) {
        return r->us_out_fmt[(addr - RV350_3D_US_OUT_FMT_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_ALU_RGB_ADDR_0,
                          RV350_3D_MAX_US_ALU)) {
        return r->us_alu_rgb_addr[(addr - RV350_3D_US_ALU_RGB_ADDR_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_ALU_ALPHA_ADDR_0,
                          RV350_3D_MAX_US_ALU)) {
        return r->us_alu_alpha_addr[(addr - RV350_3D_US_ALU_ALPHA_ADDR_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_ALU_RGB_INST_0,
                          RV350_3D_MAX_US_ALU)) {
        return r->us_alu_rgb_inst[(addr - RV350_3D_US_ALU_RGB_INST_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_ALU_ALPHA_INST_0,
                          RV350_3D_MAX_US_ALU)) {
        return r->us_alu_alpha_inst[(addr - RV350_3D_US_ALU_ALPHA_INST_0) / 4u];
    }
    if (rv350_3d_in_range(addr, RV350_3D_PFS_PARAM_0,
                          RV350_3D_MAX_PFS_PARAMS * 4)) {
        i = (addr - RV350_3D_PFS_PARAM_0) / 4u;
        return r->pfs_param[i / 4u][i & 3u];
    }
    switch (addr) {
    case RV350_3D_VAP_CNTL:
        return r->vap_cntl;
    case RV350_3D_VAP_VF_CNTL:
        return r->vap_vf_cntl;
    case RV350_3D_VAP_OUTPUT_VTX_FMT_0:
        return r->vap_output_vtx_fmt[0];
    case RV350_3D_VAP_OUTPUT_VTX_FMT_1:
        return r->vap_output_vtx_fmt[1];
    case RV350_3D_VAP_VTE_CNTL:
        return r->vap_vte_cntl;
    case RV350_3D_VAP_VTX_SIZE:
        return r->vap_vtx_size;
    case RV350_3D_VAP_VF_MAX_VTX_INDX:
        return r->vap_vf_max_vtx_indx;
    case RV350_3D_VAP_VF_MIN_VTX_INDX:
        return r->vap_vf_min_vtx_indx;
    case RV350_3D_VAP_CNTL_STATUS:
        return r->vap_cntl_status;
    case RV350_3D_VAP_PVS_UPLOAD_ADDRESS:
        return r->vap_pvs_upload_address;
    case RV350_3D_VAP_PVS_CNTL_1:
        return r->vap_pvs_code_cntl;
    case RV350_3D_VAP_PVS_CNTL_2:
        return r->vap_pvs_const_cntl;
    case RV350_3D_TX_ENABLE:
        return r->tx_enable;
    case RV350_3D_GB_ENABLE:
        return r->gb_enable;
    case RV350_3D_RE_POINTSIZE:
        return r->re_pointsize;
    case RV350_3D_RE_POINT_MINMAX:
        return r->re_point_minmax;
    case RV350_3D_RE_SHADE_MODEL:
        return r->shade_model;
    case RV350_3D_SU_CULL_MODE:
        return r->su_cull_mode;
    case RV350_3D_RS_COUNT:
        return r->rs_count;
    case RV350_3D_RS_INST_COUNT:
        return r->rs_inst_count;
    case RV350_3D_SC_SCISSORS_TL:
        return r->sc_scissors_tl;
    case RV350_3D_SC_SCISSORS_BR:
        return r->sc_scissors_br;
    case RV350_3D_US_CONFIG:
        return r->us_config;
    case RV350_3D_US_PIXSIZE:
        return r->us_pixsize;
    case RV350_3D_US_CODE_OFFSET:
        return r->us_code_offset;
    case RV350_3D_US_W_FMT:
        return r->us_w_fmt;
    case RV350_3D_FG_ALPHA_TEST:
        return r->alpha_test;
    case RV350_3D_RB3D_CCTL:
        return 0;
    case RV350_3D_RB3D_CBLEND:
        return r->rb3d_cblend;
    case RV350_3D_RB3D_ABLEND:
        return r->rb3d_ablend;
    case RV350_3D_RB3D_COLOR_CHANNEL_MASK:
        return r->rb3d_color_channel_mask;
    case RV350_3D_RB3D_BLEND_COLOR:
        return r->rb3d_blend_color;
    case RV350_3D_ZB_CNTL:
        return r->zb_cntl;
    case RV350_3D_ZB_ZSTENCILCNTL:
        return r->zb_zstencilcntl;
    case RV350_3D_ZB_STENCILREFMASK:
        return r->zb_stencilrefmask;
    case RV350_3D_ZB_FORMAT:
        return r->zb_format;
    case RV350_3D_ZB_DEPTHOFFSET:
        return r->zb_depthoffset;
    case RV350_3D_ZB_DEPTHPITCH:
        return r->zb_depthpitch;
    case RV350_3D_ZB_DEPTHCLEARVALUE:
        return r->zb_depthclearvalue;
    case RV350_3D_ZB_BW_CNTL:
        return r->zb_bw_cntl;
    default:
        break;
    }
    for (i = 0; i < 3; i++) {
        if (addr == RV350_3D_SE_VPORT_XSCALE + i * 8u) {
            return r->vport_scale[i];
        }
        if (addr == RV350_3D_SE_VPORT_XOFFSET + i * 8u) {
            return r->vport_offset[i];
        }
    }
    return 0;
}

void rv350_3d_write(RV350State *s, uint32_t addr, uint32_t value)
{
    RV3503DState *r = &s->r3d;
    uint32_t unit;
    unsigned i;

    if (addr == RV350_3D_SC_CLIPRECT_RULE) {
        r->sc_cliprect_rule = value & 0xffffu;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_SC_CLIPRECT_TL_0, 8)) {
        r->sc_cliprect[(addr - RV350_3D_SC_CLIPRECT_TL_0) / 4] = value;
        return;
    }
    if (addr == RV350_3D_GB_TILE_CONFIG) {
        r->gb_tile_config = value;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_GA_POINT_S0, 4)) {
        r->ga_point_tex[(addr - RV350_3D_GA_POINT_S0) / 4] = value;
        return;
    }
    if (addr == RV350_3D_VAP_VTX_NUM_ARRAYS) {
        r->vap_vtx_num_arrays = value;
        r->varray_count = MIN(value & 0x1fu, RV350_3D_MAX_VARRAYS);
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_VAP_VTX_AOS_ATTR01, 24)) {
        unsigned word = (addr - RV350_3D_VAP_VTX_AOS_ATTR01) / 4;
        unsigned array = (word / 3) * 2;

        r->vap_vtx_aos[word] = value;
        if (word % 3 == 0) {
            for (i = 0; i < 2; i++) {
                r->varray[array + i].size_dw = (value >> (i * 16)) & 0x7fu;
                r->varray[array + i].stride_dw =
                    (value >> (i * 16 + 8)) & 0x7fu;
            }
        } else {
            r->varray[array + word % 3 - 1].addr = value;
        }
        return;
    }
    if (rv350_3d_tx_reg(addr, &unit)) {
        if (rv350_3d_in_range(addr, RV350_3D_TX_FILTER0_0, 16)) {
            r->tx_filter0[unit] = value;
        } else if (rv350_3d_in_range(addr, RV350_3D_TX_FILTER1_0, 16)) {
            r->tx_filter1[unit] = value;
        } else if (rv350_3d_in_range(addr, RV350_3D_TX_SIZE_0, 16)) {
            r->tx_size[unit] = value;
        } else if (rv350_3d_in_range(addr, RV350_3D_TX_FORMAT_0, 16)) {
            r->tx_format[unit] = value;
        } else if (rv350_3d_in_range(addr, RV350_3D_TX_PITCH_0, 16)) {
            r->tx_pitch[unit] = value;
        } else if (rv350_3d_in_range(addr, RV350_3D_TX_OFFSET_0, 16)) {
            r->tx_offset[unit] = value;
        } else {
            r->tx_border[unit] = value;
        }
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_VAP_PROG_STREAM_CNTL_0, 8)) {
        r->vap_prog_stream_cntl[
            (addr - RV350_3D_VAP_PROG_STREAM_CNTL_0) / 4u] = value;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_VAP_PROG_STREAM_CNTL_EXT_0, 8)) {
        r->vap_prog_stream_cntl_ext[
            (addr - RV350_3D_VAP_PROG_STREAM_CNTL_EXT_0) / 4u] = value;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_RB3D_COLOROFFSET0, 4)) {
        r->coloroffset[(addr - RV350_3D_RB3D_COLOROFFSET0) / 4u] = value;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_RB3D_COLORPITCH0, 4)) {
        r->colorpitch[(addr - RV350_3D_RB3D_COLORPITCH0) / 4u] = value;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_RS_IP_0, 8)) {
        r->rs_ip[(addr - RV350_3D_RS_IP_0) / 4u] = value;
        r->rs_program_loaded = true;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_RS_INST_0, 8)) {
        r->rs_inst[(addr - RV350_3D_RS_INST_0) / 4u] = value;
        r->rs_program_loaded = true;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_CODE_ADDR_0, 4)) {
        r->us_code_addr[(addr - RV350_3D_US_CODE_ADDR_0) / 4u] = value;
        if (value) {
            r->us_program_loaded = true;
        }
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_TEX_INST_0, 32)) {
        r->us_tex_inst[(addr - RV350_3D_US_TEX_INST_0) / 4u] = value;
        if (value) {
            r->us_program_loaded = true;
        }
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_OUT_FMT_0, 4)) {
        r->us_out_fmt[(addr - RV350_3D_US_OUT_FMT_0) / 4u] = value;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_ALU_RGB_ADDR_0,
                          RV350_3D_MAX_US_ALU)) {
        r->us_alu_rgb_addr[(addr - RV350_3D_US_ALU_RGB_ADDR_0) / 4u] = value;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_ALU_ALPHA_ADDR_0,
                          RV350_3D_MAX_US_ALU)) {
        r->us_alu_alpha_addr[(addr - RV350_3D_US_ALU_ALPHA_ADDR_0) / 4u] =
            value;
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_ALU_RGB_INST_0,
                          RV350_3D_MAX_US_ALU)) {
        r->us_alu_rgb_inst[(addr - RV350_3D_US_ALU_RGB_INST_0) / 4u] = value;
        if (value) {
            r->us_program_loaded = true;
        }
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_US_ALU_ALPHA_INST_0,
                          RV350_3D_MAX_US_ALU)) {
        r->us_alu_alpha_inst[(addr - RV350_3D_US_ALU_ALPHA_INST_0) / 4u] =
            value;
        if (value) {
            r->us_program_loaded = true;
        }
        return;
    }
    if (rv350_3d_in_range(addr, RV350_3D_PFS_PARAM_0,
                          RV350_3D_MAX_PFS_PARAMS * 4)) {
        i = (addr - RV350_3D_PFS_PARAM_0) / 4u;
        r->pfs_param[i / 4u][i & 3u] = value;
        return;
    }
    switch (addr) {
    case RV350_3D_VAP_PORT_IDX0:
        rv350_3d_push_index(s, value);
        break;
    case RV350_3D_VAP_CNTL:
        r->vap_cntl = value;
        break;
    case RV350_3D_VAP_VF_CNTL:
        r->vap_vf_cntl = value;
        break;
    case RV350_3D_VAP_OUTPUT_VTX_FMT_0:
        r->vap_output_vtx_fmt[0] = value;
        break;
    case RV350_3D_VAP_OUTPUT_VTX_FMT_1:
        r->vap_output_vtx_fmt[1] = value;
        break;
    case RV350_3D_VAP_VTE_CNTL:
        r->vap_vte_cntl = value;
        break;
    case RV350_3D_VAP_VTX_SIZE:
        r->vap_vtx_size = value;
        break;
    case RV350_3D_VAP_VF_MAX_VTX_INDX:
        r->vap_vf_max_vtx_indx = value;
        break;
    case RV350_3D_VAP_VF_MIN_VTX_INDX:
        r->vap_vf_min_vtx_indx = value;
        break;
    case RV350_3D_VAP_CNTL_STATUS:
        r->vap_cntl_status = value;
        break;
    case RV350_3D_VAP_PVS_UPLOAD_ADDRESS:
        r->vap_pvs_upload_address = value < RV350_3D_MAX_PVS_VECTORS ?
                                    value : value % RV350_3D_MAX_PVS_VECTORS;
        r->vap_pvs_upload_sub = 0;
        break;
    case RV350_3D_VAP_PVS_UPLOAD_DATA:
    case RV350_3D_VAP_PVS_UPLOAD_DATA32:
        if (r->vap_pvs_upload_address < RV350_3D_MAX_PVS_VECTORS) {
            r->vap_pvs[r->vap_pvs_upload_address]
                       [r->vap_pvs_upload_sub] = value;
            if (++r->vap_pvs_upload_sub == 4) {
                r->vap_pvs_upload_sub = 0;
                if (++r->vap_pvs_upload_address ==
                    RV350_3D_MAX_PVS_VECTORS) {
                    r->vap_pvs_upload_address = 0;
                }
            }
        }
        break;
    case RV350_3D_VAP_PVS_CNTL_1:
        r->vap_pvs_code_cntl = value;
        break;
    case RV350_3D_VAP_PVS_CNTL_2:
        r->vap_pvs_const_cntl = value;
        break;
    case RV350_3D_TX_ENABLE:
        r->tx_enable = value;
        break;
    case RV350_3D_GB_ENABLE:
        r->gb_enable = value;
        break;
    case RV350_3D_RE_POINTSIZE:
        r->re_pointsize = value;
        break;
    case RV350_3D_RE_POINT_MINMAX:
        r->re_point_minmax = value;
        break;
    case RV350_3D_RE_SHADE_MODEL:
        r->shade_model = value;
        break;
    case RV350_3D_SU_CULL_MODE:
        r->su_cull_mode = value;
        break;
    case RV350_3D_RS_COUNT:
        r->rs_count = value;
        r->rs_program_loaded = true;
        break;
    case RV350_3D_RS_INST_COUNT:
        r->rs_inst_count = value;
        r->rs_program_loaded = true;
        break;
    case RV350_3D_SC_SCISSORS_TL:
        r->sc_scissors_tl = value;
        break;
    case RV350_3D_SC_SCISSORS_BR:
        r->sc_scissors_br = value;
        break;
    case RV350_3D_US_CONFIG:
        r->us_config = value;
        break;
    case RV350_3D_US_PIXSIZE:
        r->us_pixsize = value;
        break;
    case RV350_3D_US_CODE_OFFSET:
        r->us_code_offset = value;
        if (value) {
            r->us_program_loaded = true;
        }
        break;
    case RV350_3D_US_W_FMT:
        r->us_w_fmt = value;
        break;
    case RV350_3D_FG_ALPHA_TEST:
        r->alpha_test = value;
        break;
    case RV350_3D_RB3D_CBLEND:
        r->rb3d_cblend = value;
        break;
    case RV350_3D_RB3D_ABLEND:
        r->rb3d_ablend = value;
        break;
    case RV350_3D_RB3D_COLOR_CHANNEL_MASK:
        r->rb3d_color_channel_mask = value;
        break;
    case RV350_3D_RB3D_BLEND_COLOR:
        r->rb3d_blend_color = value;
        break;
    case RV350_3D_ZB_CNTL:
        r->zb_cntl = value;
        break;
    case RV350_3D_ZB_ZSTENCILCNTL:
        r->zb_zstencilcntl = value;
        break;
    case RV350_3D_ZB_STENCILREFMASK:
        r->zb_stencilrefmask = value;
        break;
    case RV350_3D_ZB_FORMAT:
        r->zb_format = value;
        break;
    case RV350_3D_ZB_DEPTHOFFSET:
        r->zb_depthoffset = value;
        break;
    case RV350_3D_ZB_DEPTHPITCH:
        r->zb_depthpitch = value;
        break;
    case RV350_3D_ZB_DEPTHCLEARVALUE:
        r->zb_depthclearvalue = value;
        break;
    case RV350_3D_ZB_BW_CNTL:
        r->zb_bw_cntl = value;
        break;
    default:
        for (i = 0; i < 3; i++) {
            if (addr == RV350_3D_SE_VPORT_XSCALE + i * 8u) {
                r->vport_scale[i] = value;
                return;
            }
            if (addr == RV350_3D_SE_VPORT_XOFFSET + i * 8u) {
                r->vport_offset[i] = value;
                return;
            }
        }
        break;
    }
}

void rv350_3d_reset(RV350State *s)
{
    g_free(s->r3d.idx_buf);
    memset(&s->r3d, 0, sizeof(s->r3d));
    s->r3d.rb3d_color_channel_mask = 0xfu;
    s->r3d.sc_cliprect_rule = 0xffffu;
}
