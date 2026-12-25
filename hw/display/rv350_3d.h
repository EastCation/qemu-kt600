/*
 * ATI RV350 3D engine state.
 *
 * The model keeps guest-visible register state and a software reference
 * pipeline.  It is intentionally split into vertex, texture, fragment and
 * per-pixel modules so that hardware semantics do not depend on a future host
 * renderer.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_RV350_3D_H
#define HW_DISPLAY_RV350_3D_H

#include <stdbool.h>
#include <stdint.h>
#include "rv350_vertex.h"

struct RV350State;

#define RV350_3D_MAX_TEXTURE_UNITS 16
#define RV350_3D_MAX_US_ALU       64
#define RV350_3D_MAX_US_TEX       32
#define RV350_3D_MAX_PFS_PARAMS   32
#define RV350_3D_MAX_PVS_VECTORS  1536

typedef struct RV3503DState {
    uint32_t vap_cntl;
    uint32_t vap_cntl_status;
    uint32_t vap_vf_cntl;
    uint32_t vap_vtx_size;
    uint32_t vap_vf_max_vtx_indx;
    uint32_t vap_vf_min_vtx_indx;
    uint32_t vap_output_vtx_fmt[2];
    uint32_t vap_prog_stream_cntl[8];
    uint32_t vap_prog_stream_cntl_ext[8];
    uint32_t vap_vte_cntl;
    uint32_t vap_pvs_code_cntl;
    uint32_t vap_pvs_const_cntl;
    uint32_t vap_pvs_upload_address;
    uint32_t vap_pvs_upload_sub;
    uint32_t vap_pvs[RV350_3D_MAX_PVS_VECTORS][4];

    uint32_t vport_scale[3];
    uint32_t vport_offset[3];

    RV3503DVertexArray varray[RV350_3D_MAX_VARRAYS];
    unsigned varray_count;
    uint32_t vap_vtx_num_arrays;
    uint32_t vap_vtx_aos[24];

    uint32_t coloroffset[4];
    uint32_t colorpitch[4];
    uint32_t gb_enable;
    uint32_t gb_tile_config;
    uint32_t ga_point_tex[4];
    uint32_t re_pointsize;
    uint32_t re_point_minmax;

    uint32_t tx_enable;
    uint32_t tx_filter0[RV350_3D_MAX_TEXTURE_UNITS];
    uint32_t tx_filter1[RV350_3D_MAX_TEXTURE_UNITS];
    uint32_t tx_size[RV350_3D_MAX_TEXTURE_UNITS];
    uint32_t tx_format[RV350_3D_MAX_TEXTURE_UNITS];
    uint32_t tx_pitch[RV350_3D_MAX_TEXTURE_UNITS];
    uint32_t tx_offset[RV350_3D_MAX_TEXTURE_UNITS];
    uint32_t tx_border[RV350_3D_MAX_TEXTURE_UNITS];

    uint32_t us_config;
    uint32_t us_pixsize;
    uint32_t us_code_offset;
    uint32_t us_code_addr[4];
    uint32_t us_tex_inst[RV350_3D_MAX_US_TEX];
    uint32_t us_out_fmt[4];
    uint32_t us_w_fmt;
    uint32_t us_alu_rgb_addr[RV350_3D_MAX_US_ALU];
    uint32_t us_alu_alpha_addr[RV350_3D_MAX_US_ALU];
    uint32_t us_alu_rgb_inst[RV350_3D_MAX_US_ALU];
    uint32_t us_alu_alpha_inst[RV350_3D_MAX_US_ALU];
    uint32_t pfs_param[RV350_3D_MAX_PFS_PARAMS][4];
    bool us_program_loaded;

    uint32_t alpha_test;
    uint32_t rb3d_cblend;
    uint32_t rb3d_ablend;
    uint32_t rb3d_color_channel_mask;
    uint32_t rb3d_blend_color;
    uint32_t zb_cntl;
    uint32_t zb_zstencilcntl;
    uint32_t zb_stencilrefmask;
    uint32_t zb_format;
    uint32_t zb_depthoffset;
    uint32_t zb_depthpitch;
    uint32_t zb_bw_cntl;
    uint32_t zb_depthclearvalue;
    uint32_t shade_model;
    uint32_t su_cull_mode;
    uint32_t rs_count;
    uint32_t rs_inst_count;
    uint32_t rs_ip[8];
    uint32_t rs_inst[8];
    bool rs_program_loaded;
    uint32_t sc_scissors_tl;
    uint32_t sc_scissors_br;
    uint32_t sc_cliprect[8];
    uint32_t sc_cliprect_rule;

    bool idx_pending;
    uint32_t idx_vf_cntl;
    uint32_t idx_total;
    uint32_t idx_have;
    uint32_t *idx_buf;

    uint64_t draws;
    uint64_t triangles;
    uint64_t pixels;
    uint64_t unsupported;
} RV3503DState;

void rv350_3d_reset(struct RV350State *s);
bool rv350_3d_is_reg(uint32_t addr);
uint32_t rv350_3d_read(struct RV350State *s, uint32_t addr);
void rv350_3d_write(struct RV350State *s, uint32_t addr, uint32_t value);
void rv350_3d_packet3(struct RV350State *s, uint32_t op,
                      const uint32_t *payload, uint32_t count);

#endif /* HW_DISPLAY_RV350_3D_H */
