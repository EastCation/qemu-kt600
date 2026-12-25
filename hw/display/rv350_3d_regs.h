/*
 * ATI RV350 3D register and packet definitions used by the software pipeline.
 *
 * Offsets are the R300/RV350 MMIO offsets documented by Linux
 * drivers/gpu/drm/radeon/r300_reg.h and the register-name lists in
 * drivers/gpu/drm/radeon/reg_srcs/{r420,rv515}.  Bit fields that are not
 * confirmed by that header are marked in the Phase 4.1 evidence record.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_RV350_3D_REGS_H
#define HW_DISPLAY_RV350_3D_REGS_H

/* Vertex and viewport. */
#define RV350_3D_SE_VPORT_XSCALE            0x1d98
#define RV350_3D_SE_VPORT_XOFFSET           0x1d9c
#define RV350_3D_SE_VPORT_YSCALE            0x1da0
#define RV350_3D_SE_VPORT_YOFFSET           0x1da4
#define RV350_3D_SE_VPORT_ZSCALE            0x1da8
#define RV350_3D_SE_VPORT_ZOFFSET           0x1dac

#define RV350_3D_VAP_PORT_IDX0              0x2040
#define RV350_3D_VAP_CNTL                   0x2080
#define RV350_3D_VAP_VF_CNTL                0x2084
#define RV350_3D_VAP_OUTPUT_VTX_FMT_0       0x2090
#define RV350_3D_VAP_OUTPUT_VTX_FMT_1       0x2094
#define RV350_3D_VAP_VTE_CNTL               0x20b0
#define RV350_3D_VAP_VTX_SIZE               0x20b4
#define RV350_3D_VAP_VTX_NUM_ARRAYS         0x20c0
#define RV350_3D_VAP_VTX_AOS_ATTR01         0x20c4
#define RV350_3D_VAP_VF_MAX_VTX_INDX        0x2134
#define RV350_3D_VAP_VF_MIN_VTX_INDX        0x2138
#define RV350_3D_VAP_CNTL_STATUS            0x2140
#define RV350_3D_VAP_PROG_STREAM_CNTL_0     0x2150
#define RV350_3D_VAP_PROG_STREAM_CNTL_EXT_0 0x21e0
#define RV350_3D_VAP_PVS_UPLOAD_ADDRESS     0x2200
#define RV350_3D_VAP_PVS_UPLOAD_DATA32      0x2204
#define RV350_3D_VAP_PVS_UPLOAD_DATA        0x2208
#define RV350_3D_VAP_PVS_CNTL_1             0x22d0
#define RV350_3D_VAP_PVS_CNTL_2             0x22d4

#define RV350_3D_VTE_X_SCALE_ENA            (1u << 0)
#define RV350_3D_VTE_X_OFFSET_ENA           (1u << 1)
#define RV350_3D_VTE_Y_SCALE_ENA            (1u << 2)
#define RV350_3D_VTE_Y_OFFSET_ENA           (1u << 3)
#define RV350_3D_VTE_Z_SCALE_ENA            (1u << 4)
#define RV350_3D_VTE_Z_OFFSET_ENA           (1u << 5)
#define RV350_3D_VTX_XY_FMT                 (1u << 8)
#define RV350_3D_VTX_Z_FMT                  (1u << 9)
#define RV350_3D_VTX_W0_FMT                 (1u << 10)
#define RV350_3D_VTX_W0_NORMALIZE           (1u << 11)

#define RV350_3D_VAP_TCL_BYPASS             (1u << 8)
#define RV350_3D_DX_CLIP_SPACE_DEF          (1u << 22)

#define RV350_3D_VF_PRIM(v)                 ((v) & 0xfu)
#define RV350_3D_VF_WALK(v)                 (((v) >> 4) & 3u)
#define RV350_3D_VF_INDEX32                 (1u << 11)
#define RV350_3D_VF_COUNT(v)                ((v) >> 16)

#define RV350_3D_PRIM_POINTS                1u
#define RV350_3D_PRIM_LINES                 2u
#define RV350_3D_PRIM_LINE_STRIP            3u
#define RV350_3D_PRIM_TRIANGLES             4u
#define RV350_3D_PRIM_TRIANGLE_FAN          5u
#define RV350_3D_PRIM_TRIANGLE_STRIP        6u
#define RV350_3D_PRIM_QUADS                 13u
#define RV350_3D_PRIM_QUAD_STRIP            14u
#define RV350_3D_PRIM_POLYGON               15u

#define RV350_3D_WALK_INDICES               1u
#define RV350_3D_WALK_VERTEX_LIST           2u
#define RV350_3D_WALK_EMBEDDED              3u

#define RV350_3D_VTX_FMT_POS_PRESENT        (1u << 0)
#define RV350_3D_VTX_FMT_COLOR_0_PRESENT    (1u << 1)
#define RV350_3D_VTX_FMT_COLOR_1_PRESENT    (1u << 2)
#define RV350_3D_VTX_FMT_COLOR_2_PRESENT    (1u << 3)
#define RV350_3D_VTX_FMT_COLOR_3_PRESENT    (1u << 4)
#define RV350_3D_VTX_FMT_PSIZE_PRESENT      (1u << 16)
#define RV350_3D_VTX_FMT_TEX_COUNT(v, n)    (((v) >> (3u * (n))) & 7u)

#define RV350_3D_STREAM_TYPE(v)             ((v) & 0xfu)
#define RV350_3D_STREAM_DEST(v)             (((v) >> 8) & 0x1fu)
#define RV350_3D_STREAM_LAST_VEC            (1u << 13)
#define RV350_3D_STREAM_SIGNED              (1u << 14)
#define RV350_3D_STREAM_NORMALIZE           (1u << 15)

/* Vertex data types (Mesa r300_reg.h). */
#define RV350_3D_DT_FLOAT_1                 0
#define RV350_3D_DT_FLOAT_2                 1
#define RV350_3D_DT_FLOAT_3                 2
#define RV350_3D_DT_FLOAT_4                 3
#define RV350_3D_DT_BYTE                    4
#define RV350_3D_DT_D3DCOLOR                5
#define RV350_3D_DT_SHORT_2                 6
#define RV350_3D_DT_SHORT_4                 7
#define RV350_3D_DT_VEC3_TTT                8
#define RV350_3D_DT_VEC3_EET                9
#define RV350_3D_DT_FLOAT_8                 10
#define RV350_3D_DT_FLT16_2                 11
#define RV350_3D_DT_FLT16_4                 12

/* Texture unit registers. */
#define RV350_3D_TX_ENABLE                  0x4104
#define RV350_3D_TX_FILTER0_0               0x4400
#define RV350_3D_TX_FILTER1_0               0x4440
#define RV350_3D_TX_SIZE_0                  0x4480
#define RV350_3D_TX_FORMAT_0                0x44c0
#define RV350_3D_TX_PITCH_0                 0x4500
#define RV350_3D_TX_OFFSET_0                0x4540
#define RV350_3D_TX_BORDER_COLOR_0          0x45c0

#define RV350_3D_TX_WRAP_S_MASK             0x7u
#define RV350_3D_TX_WRAP_T_SHIFT            3
#define RV350_3D_TX_WRAP_T_MASK             0x7u
#define RV350_3D_TX_MAG_FILTER_SHIFT        9
#define RV350_3D_TX_MAG_FILTER_MASK         3u
#define RV350_3D_TX_MIN_FILTER_SHIFT        11
#define RV350_3D_TX_MIN_FILTER_MASK         0xfu
#define RV350_3D_TX_REPEAT                  0u
#define RV350_3D_TX_MIRRORED                1u
#define RV350_3D_TX_CLAMP_TO_EDGE           2u
#define RV350_3D_TX_CLAMP                   4u
#define RV350_3D_TX_CLAMP_TO_BORDER         6u
#define RV350_3D_TX_FILTER_NEAREST          1u
#define RV350_3D_TX_FILTER_LINEAR           2u

#define RV350_3D_TX_SIZE_WIDTH_MASK         0x7ffu
#define RV350_3D_TX_SIZE_HEIGHT_SHIFT       11
#define RV350_3D_TX_SIZE_HEIGHT_MASK        0x7ffu
#define RV350_3D_TX_SIZE_MAX_MIP_SHIFT      26
#define RV350_3D_TX_SIZE_MAX_MIP_MASK       0xfu
#define RV350_3D_TX_SIZE_PROJECTED          (1u << 30)
#define RV350_3D_TX_SIZE_PITCH_EN           (1u << 31)

#define RV350_3D_TX_FORMAT_MASK             0x1fu
#define RV350_3D_TX_FORMAT_SIGNED_SHIFT     5
#define RV350_3D_TX_FORMAT_A_SHIFT          9
#define RV350_3D_TX_FORMAT_R_SHIFT          12
#define RV350_3D_TX_FORMAT_G_SHIFT          15
#define RV350_3D_TX_FORMAT_B_SHIFT          18
#define RV350_3D_TX_FORMAT_CUBE_MAP         (1u << 26)

#define RV350_3D_TX_FORMAT_Y8X8             0x3
#define RV350_3D_TX_FORMAT_Z5Y6X5           0x6
#define RV350_3D_TX_FORMAT_W4Z4Y4X4         0xa
#define RV350_3D_TX_FORMAT_W1Z5Y5X5         0xb
#define RV350_3D_TX_FORMAT_W8Z8Y8X8         0xc
#define RV350_3D_TX_FORMAT_A8R8G8B8         0x13

#define RV350_3D_TX_OFFSET_MASK             0xffffffe0u
#define RV350_3D_TX_OFFSET_MACRO_TILE       (1u << 2)
#define RV350_3D_TX_OFFSET_MICRO_TILE       (1u << 3)

/* Point rasterization. */
#define RV350_3D_GB_ENABLE                  0x4008
#define RV350_3D_GB_TILE_CONFIG             0x4018
#define RV350_3D_GB_SUBPIXEL_1_16           (1u << 16)
#define RV350_3D_GA_POINT_S0                0x4200
#define RV350_3D_GB_POINT_STUFF_ENABLE      (1u << 0)
#define RV350_3D_RE_POINTSIZE               0x421c
#define RV350_3D_RE_POINT_MINMAX            0x4230
#define RV350_3D_POINT_MIN_SHIFT            0
#define RV350_3D_POINT_MAX_SHIFT            16
#define RV350_3D_POINTSIZE_Y_SHIFT          0
#define RV350_3D_POINTSIZE_X_SHIFT          16
#define RV350_3D_POINTSIZE_MASK             0xffffu

/* Fragment shader / US registers. */
#define RV350_3D_US_CONFIG                  0x4600
#define RV350_3D_US_PIXSIZE                 0x4604
#define RV350_3D_US_CODE_OFFSET             0x4608
#define RV350_3D_US_CODE_ADDR_0             0x4610
#define RV350_3D_US_TEX_INST_0              0x4620
#define RV350_3D_US_OUT_FMT_0               0x46a4
#define RV350_3D_US_W_FMT                   0x46b4
#define RV350_3D_US_ALU_RGB_ADDR_0          0x46c0
#define RV350_3D_US_ALU_ALPHA_ADDR_0        0x47c0
#define RV350_3D_US_ALU_RGB_INST_0          0x48c0
#define RV350_3D_US_ALU_ALPHA_INST_0        0x49c0
#define RV350_3D_FG_ALPHA_TEST              0x4bd4
#define RV350_3D_PFS_PARAM_0                0x4c00

#define RV350_3D_US_CONFIG_LAST_NODE_MASK   3u
#define RV350_3D_US_CONFIG_FIRST_NODE_TEX   (1u << 3)

/* Render target, depth/stencil and blending. */
#define RV350_3D_RS_COUNT                   0x4300
#define RV350_3D_RS_INST_COUNT              0x4304
#define RV350_3D_RS_IP_0                    0x4310
#define RV350_3D_RS_INST_0                  0x4330
#define RV350_3D_RE_SHADE_MODEL             0x4278
#define RV350_3D_RE_SHADE_MODEL_SMOOTH      0x3aaaau
#define RV350_3D_RE_SHADE_MODEL_FLAT        0x39595u
#define RV350_3D_SU_CULL_MODE               0x42b8
#define RV350_3D_CULL_FRONT                 (1u << 0)
#define RV350_3D_CULL_BACK                  (1u << 1)
#define RV350_3D_FRONT_FACE_CW              (1u << 2)

#define RV350_3D_RB3D_CCTL                  0x4e00
#define RV350_3D_RB3D_CBLEND                0x4e04
#define RV350_3D_RB3D_ABLEND                0x4e08
#define RV350_3D_RB3D_COLOR_CHANNEL_MASK    0x4e0c
#define RV350_3D_RB3D_BLEND_COLOR           0x4e10
#define RV350_3D_RB3D_COLOROFFSET0          0x4e28
#define RV350_3D_RB3D_COLORPITCH0           0x4e38

#define RV350_3D_COLORPITCH_MASK            0x3ffeu
#define RV350_3D_COLOR_TILE_ENABLE          (1u << 16)
#define RV350_3D_COLOR_MICROTILE_ENABLE     (1u << 17)
#define RV350_3D_COLOR_FORMAT_SHIFT         21
#define RV350_3D_COLOR_FORMAT_MASK          0xfu
#define RV350_3D_CF_ARGB1555                3u
#define RV350_3D_CF_RGB565                  4u
#define RV350_3D_CF_ARGB8888                6u
#define RV350_3D_CF_ARGB32323232            7u
#define RV350_3D_CF_ARGB4444                15u

#define RV350_3D_ZB_CNTL                    0x4f00
#define RV350_3D_ZB_ZSTENCILCNTL            0x4f04
#define RV350_3D_ZB_STENCILREFMASK          0x4f08
#define RV350_3D_ZB_FORMAT                  0x4f10
#define RV350_3D_ZB_DEPTHOFFSET             0x4f20
#define RV350_3D_ZB_DEPTHPITCH              0x4f24
#define RV350_3D_ZB_DEPTHCLEARVALUE         0x4f28
#define RV350_3D_ZB_BW_CNTL                0x4f1c
#define RV350_3D_ZB_CB_CLEAR               (1u << 5)

#define RV350_3D_ZB_STENCIL_ENABLE          (1u << 0)
#define RV350_3D_ZB_Z_ENABLE                (1u << 1)
#define RV350_3D_ZB_Z_WRITE_ENABLE          (1u << 2)
#define RV350_3D_ZB_STENCIL_FRONT_BACK      (1u << 4)

#define RV350_3D_ZB_FORMAT_16Z              0u
#define RV350_3D_ZB_FORMAT_24Z8S            2u

#define RV350_3D_BLEND_ENABLE                (1u << 0)
#define RV350_3D_BLEND_SEPARATE_ALPHA       (1u << 1)
#define RV350_3D_BLEND_FCN_SHIFT            12
#define RV350_3D_BLEND_FCN_MASK             7u
#define RV350_3D_BLEND_SRC_SHIFT            16
#define RV350_3D_BLEND_DST_SHIFT            24
#define RV350_3D_BLEND_FACTOR_MASK          63u

#define RV350_3D_BLEND_ZERO                 32u
#define RV350_3D_BLEND_ONE                  33u
#define RV350_3D_BLEND_SRC_COLOR            34u
#define RV350_3D_BLEND_ONE_MINUS_SRC_COLOR  35u
#define RV350_3D_BLEND_DST_COLOR            36u
#define RV350_3D_BLEND_ONE_MINUS_DST_COLOR  37u
#define RV350_3D_BLEND_SRC_ALPHA            38u
#define RV350_3D_BLEND_ONE_MINUS_SRC_ALPHA  39u
#define RV350_3D_BLEND_DST_ALPHA            40u
#define RV350_3D_BLEND_ONE_MINUS_DST_ALPHA  41u
#define RV350_3D_BLEND_SRC_ALPHA_SATURATE   42u
#define RV350_3D_BLEND_CONST_COLOR          43u
#define RV350_3D_BLEND_ONE_MINUS_CONST_COLOR 44u
#define RV350_3D_BLEND_CONST_ALPHA          45u
#define RV350_3D_BLEND_ONE_MINUS_CONST_ALPHA 46u

/* Scissor (coordinates are biased by 1440). */
#define RV350_3D_SC_CLIPRECT_TL_0           0x43b0
#define RV350_3D_SC_CLIPRECT_RULE           0x43d0
#define RV350_3D_SC_SCISSORS_TL             0x43e0
#define RV350_3D_SC_SCISSORS_BR             0x43e4
#define RV350_3D_SCISSOR_BIAS               1440
#define RV350_3D_SCISSOR_COORD_MASK         0x1fffu

/* Primitive processor / PM4 packet3 opcodes. */
#define RV350_PM4_NOP                       0x10u
#define RV350_PM4_WAIT_FOR_IDLE             0x26u
#define RV350_PM4_3D_DRAW_VBUF              0x28u
#define RV350_PM4_3D_DRAW_IMMD              0x29u
#define RV350_PM4_3D_DRAW_INDX              0x2au
#define RV350_PM4_3D_LOAD_VBPNTR            0x2fu
#define RV350_PM4_3D_CLEAR_ZMASK            0x32u
#define RV350_PM4_INDX_BUFFER               0x33u
#define RV350_PM4_3D_DRAW_VBUF_2            0x34u
#define RV350_PM4_3D_DRAW_IMMD_2            0x35u
#define RV350_PM4_3D_DRAW_INDX_2            0x36u
#define RV350_PM4_3D_DRAW_128               0x39u

#endif /* HW_DISPLAY_RV350_3D_REGS_H */
