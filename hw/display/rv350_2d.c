/*
 * ATI RV350 legacy GUI 2D block (Phase 3.5A)
 *
 * Phase 3.5A implements the register file and solid fill only.  BitBLT,
 * host data, tiling, the command processor and the 3D engine are not
 * implemented.  Registers that are only stored here have no side effects.
 *
 * Register offsets and field positions are taken from the public Linux
 * DRM radeon_reg.h.  The 2D pitch/offset encoding is cross-checked against
 * r100_reloc_pitch_offset() and the r100_blit() packet sequence.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "rv350.h"
#include "rv350_regs.h"
#include "rv350_2d.h"
#include "qemu/log.h"
#include "system/memory.h"

/* 2D register offsets (radeon_reg.h). */
#define RV350_2D_DST_OFFSET               0x1404
#define RV350_2D_HOST_DATA_PORT           0x17e4
#define RV350_2D_DST_PITCH                0x1408
#define RV350_2D_DST_WIDTH                0x140c
#define RV350_2D_DST_HEIGHT               0x1410
#define RV350_2D_SRC_X                    0x1414
#define RV350_2D_SRC_Y                    0x1418
#define RV350_2D_DST_X                    0x141c
#define RV350_2D_DST_Y                    0x1420
#define RV350_2D_SRC_PITCH_OFFSET         0x1428
#define RV350_2D_DST_PITCH_OFFSET         0x142c
#define RV350_2D_SRC_Y_X                  0x1434
#define RV350_2D_DST_Y_X                  0x1438
#define RV350_2D_DST_HEIGHT_WIDTH         0x143c
#define RV350_2D_DP_GUI_MASTER_CNTL       0x146c
#define RV350_2D_DP_BRUSH_BKGD_CLR        0x1478
#define RV350_2D_DP_BRUSH_FRGD_CLR        0x147c
#define RV350_2D_DST_WIDTH_X              0x1588
#define RV350_2D_SRC_X_Y                  0x1590
#define RV350_2D_DST_X_Y                  0x1594
#define RV350_2D_DST_WIDTH_HEIGHT         0x1598
#define RV350_2D_DST_WIDTH_X_INCY         0x159c
#define RV350_2D_DST_HEIGHT_Y             0x15a0
#define RV350_2D_SRC_OFFSET               0x15ac
#define RV350_2D_SRC_PITCH                0x15b0
#define RV350_2D_CLR_CMP_CNTL             0x15c0
#define RV350_2D_CLR_CMP_CLR_SRC          0x15c4
#define RV350_2D_CLR_CMP_CLR_DST          0x15c8
#define RV350_2D_CLR_CMP_MASK             0x15cc
#define RV350_2D_DP_SRC_FRGD_CLR          0x15d8
#define RV350_2D_DP_SRC_BKGD_CLR          0x15dc
#define RV350_2D_SC_LEFT                  0x1640
#define RV350_2D_SC_RIGHT                 0x1644
#define RV350_2D_SC_TOP                   0x1648
#define RV350_2D_SC_BOTTOM                0x164c
#define RV350_2D_SRC_SC_RIGHT             0x1654
#define RV350_2D_SRC_SC_BOTTOM            0x165c
#define RV350_2D_DP_CNTL                  0x16c0
#define RV350_2D_DP_DATATYPE              0x16c4
#define RV350_2D_DP_MIX                   0x16c8
#define RV350_2D_DP_WRITE_MASK            0x16cc
#define RV350_2D_DP_CNTL_XDIR_YDIR_YMAJOR 0x16d0
#define RV350_2D_DEFAULT_OFFSET           0x16e0
#define RV350_2D_DEFAULT_PITCH            0x16e4
#define RV350_2D_DEFAULT_SC_BOTTOM_RIGHT  0x16e8
#define RV350_2D_SC_TOP_LEFT              0x16ec
#define RV350_2D_SC_BOTTOM_RIGHT          0x16f0
#define RV350_2D_SRC_SC_BOTTOM_RIGHT      0x16f4
#define RV350_2D_DST_TILE                 0x1700
#define RV350_2D_SRC_TILE                 0x1704

/* DP_GUI_MASTER_CNTL fields (radeon_reg.h). */
#define RV350_2D_GMC_DST_PITCH_OFFSET_CNTL (1u << 1)
#define RV350_2D_GMC_SRC_PITCH_OFFSET_CNTL (1u << 0)
#define RV350_2D_GMC_SRC_CLIPPING          (1u << 2)
#define RV350_2D_GMC_DST_CLIPPING          (1u << 3)
#define RV350_2D_GMC_BRUSH_DATATYPE_MASK   (0xfu << 4)
#define RV350_2D_GMC_BRUSH_SHIFT           4
#define RV350_2D_GMC_BRUSH_SOLID_COLOR     (13u << 4)
#define RV350_2D_GMC_BRUSH_NONE            (15u << 4)
#define RV350_2D_GMC_DST_DATATYPE_MASK     (0xfu << 8)
#define RV350_2D_GMC_DST_DATATYPE_SHIFT    8
#define RV350_2D_GMC_SRC_DATATYPE_MASK     (3u << 12)
#define RV350_2D_GMC_SRC_DATATYPE_COLOR    (3u << 12)
#define RV350_2D_GMC_BYTE_LSB_TO_MSB       (1u << 14)
#define RV350_2D_GMC_ROP3_MASK             (0xffu << 16)
#define RV350_2D_GMC_ROP3_SHIFT            16
#define RV350_2D_GMC_SRC_SOURCE_MASK       (7u << 24)
#define RV350_2D_GMC_SRC_SOURCE_MEMORY     (2u << 24)
#define RV350_2D_GMC_SRC_SOURCE_HOST_DATA  (3u << 24)
#define RV350_2D_GMC_3D_FCN_EN             (1u << 27)
#define RV350_2D_GMC_CLR_CMP_CNTL_DIS      (1u << 28)
#define RV350_2D_GMC_WR_MSK_DIS            (1u << 30)
#define RV350_2D_GMC_LD_BRUSH_Y_X          (1u << 31)

/* DP_CNTL bits used by the legacy 2D engine. */
#define RV350_2D_DST_X_LEFT_TO_RIGHT       (1u << 0)
#define RV350_2D_DST_Y_TOP_TO_BOTTOM       (1u << 1)
/* DP_CNTL_XDIR_YDIR_YMAJOR: another view of the DP_CNTL direction bits. */
#define RV350_2D_XY_X_LEFT_TO_RIGHT        (1u << 31)
#define RV350_2D_XY_Y_TOP_TO_BOTTOM        (1u << 15)
#define RV350_2D_DST_TILE_MASK             (3u << 3)

/* Supported ROP3 values (radeon_reg.h). */
#define RV350_2D_ROP3_BLACKNESS            0x00
#define RV350_2D_ROP3_PATCOPY              0xf0
#define RV350_2D_ROP3_WHITENESS            0xff

#define RV350_2D_COORD_MASK                0x3fffu
#define RV350_2D_OFFSET_MASK               0x003fffffu
#define RV350_2D_PITCH_FIELD_MASK          0xffu
#define RV350_2D_TILE_MASK                 0xc0000000u

static const uint32_t rv350_2d_reg_offsets[] = {
    RV350_2D_DST_TILE,
    RV350_2D_SRC_TILE,
    RV350_2D_DST_OFFSET,
    RV350_2D_DST_PITCH,
    RV350_2D_DST_WIDTH,
    RV350_2D_DST_HEIGHT,
    RV350_2D_SRC_X,
    RV350_2D_SRC_Y,
    RV350_2D_DST_X,
    RV350_2D_DST_Y,
    RV350_2D_SRC_PITCH_OFFSET,
    RV350_2D_DST_PITCH_OFFSET,
    RV350_2D_SRC_Y_X,
    RV350_2D_DST_Y_X,
    RV350_2D_DST_HEIGHT_WIDTH,
    RV350_2D_DP_GUI_MASTER_CNTL,
    RV350_2D_DP_BRUSH_BKGD_CLR,
    RV350_2D_DP_BRUSH_FRGD_CLR,
    RV350_2D_DST_WIDTH_X,
    RV350_2D_SRC_X_Y,
    RV350_2D_DST_X_Y,
    RV350_2D_DST_WIDTH_HEIGHT,
    RV350_2D_DST_WIDTH_X_INCY,
    RV350_2D_DST_HEIGHT_Y,
    RV350_2D_SRC_OFFSET,
    RV350_2D_SRC_PITCH,
    RV350_2D_CLR_CMP_CNTL,
    RV350_2D_CLR_CMP_CLR_SRC,
    RV350_2D_CLR_CMP_CLR_DST,
    RV350_2D_CLR_CMP_MASK,
    RV350_2D_DP_SRC_FRGD_CLR,
    RV350_2D_DP_SRC_BKGD_CLR,
    RV350_2D_SC_LEFT,
    RV350_2D_SC_RIGHT,
    RV350_2D_SC_TOP,
    RV350_2D_SC_BOTTOM,
    RV350_2D_SRC_SC_RIGHT,
    RV350_2D_SRC_SC_BOTTOM,
    RV350_2D_DP_CNTL,
    RV350_2D_DP_DATATYPE,
    RV350_2D_DP_MIX,
    RV350_2D_DP_WRITE_MASK,
    RV350_2D_DP_CNTL_XDIR_YDIR_YMAJOR,
    RV350_2D_DEFAULT_OFFSET,
    RV350_2D_DEFAULT_PITCH,
    RV350_2D_DEFAULT_SC_BOTTOM_RIGHT,
    RV350_2D_SC_TOP_LEFT,
    RV350_2D_SC_BOTTOM_RIGHT,
    RV350_2D_SRC_SC_BOTTOM_RIGHT,
};

bool rv350_2d_is_reg(uint32_t addr)
{
    if (addr == RV350_2D_HOST_DATA_PORT) {
        return true;
    }
    unsigned i;

    for (i = 0; i < ARRAY_SIZE(rv350_2d_reg_offsets); i++) {
        if (addr == rv350_2d_reg_offsets[i]) {
            return true;
        }
    }
    return false;
}

static uint32_t rv350_2d_read_reg(const RV3502DRegs *r, uint32_t addr)
{
    switch (addr) {
    case RV350_2D_DST_TILE:
        return r->dst_tile;
    case RV350_2D_SRC_TILE:
        return r->src_tile;
    case RV350_2D_DST_OFFSET:
        return r->dst_offset;
    case RV350_2D_DST_PITCH:
        return r->dst_pitch;
    case RV350_2D_DST_WIDTH:
        return r->dst_width;
    case RV350_2D_DST_HEIGHT:
        return r->dst_height;
    case RV350_2D_SRC_X:
        return r->src_x;
    case RV350_2D_SRC_Y:
        return r->src_y;
    case RV350_2D_DST_X:
        return r->dst_x;
    case RV350_2D_DST_Y:
        return r->dst_y;
    case RV350_2D_SRC_PITCH_OFFSET:
        return r->src_pitch_offset;
    case RV350_2D_DST_PITCH_OFFSET:
        return r->dst_pitch_offset;
    case RV350_2D_SRC_Y_X:
        return r->src_y_x;
    case RV350_2D_DST_Y_X:
        return (r->dst_y << 16) | r->dst_x;
    case RV350_2D_DST_HEIGHT_WIDTH:
        return (r->dst_height << 16) | r->dst_width;
    case RV350_2D_DP_GUI_MASTER_CNTL:
        return r->gui_master_cntl;
    case RV350_2D_DP_BRUSH_BKGD_CLR:
        return r->brush_bg;
    case RV350_2D_DP_BRUSH_FRGD_CLR:
        return r->brush_fg;
    case RV350_2D_DST_WIDTH_X:
        return r->dst_width_x;
    case RV350_2D_SRC_X_Y:
        return r->src_x_y;
    case RV350_2D_DST_X_Y:
        return r->dst_x_y;
    case RV350_2D_DST_WIDTH_HEIGHT:
        return r->dst_width_height;
    case RV350_2D_DST_WIDTH_X_INCY:
        return r->dst_width_x_incy;
    case RV350_2D_DST_HEIGHT_Y:
        return r->dst_height_y;
    case RV350_2D_SRC_OFFSET:
        return r->src_offset;
    case RV350_2D_SRC_PITCH:
        return r->src_pitch;
    case RV350_2D_CLR_CMP_CNTL:
        return r->clr_cmp_cntl;
    case RV350_2D_CLR_CMP_CLR_SRC:
        return r->clr_cmp_src;
    case RV350_2D_CLR_CMP_CLR_DST:
        return r->clr_cmp_dst;
    case RV350_2D_CLR_CMP_MASK:
        return r->clr_cmp_mask;
    case RV350_2D_DP_SRC_FRGD_CLR:
        return r->src_fg;
    case RV350_2D_DP_SRC_BKGD_CLR:
        return r->src_bg;
    case RV350_2D_SC_LEFT:
        return r->sc_left;
    case RV350_2D_SC_RIGHT:
        return r->sc_right;
    case RV350_2D_SC_TOP:
        return r->sc_top;
    case RV350_2D_SC_BOTTOM:
        return r->sc_bottom;
    case RV350_2D_SRC_SC_RIGHT:
        return r->src_sc_right;
    case RV350_2D_SRC_SC_BOTTOM:
        return r->src_sc_bottom;
    case RV350_2D_DP_CNTL:
        return r->dp_cntl;
    case RV350_2D_DP_DATATYPE:
        return r->dp_datatype;
    case RV350_2D_DP_MIX:
        return r->dp_mix;
    case RV350_2D_DP_WRITE_MASK:
        return r->write_mask;
    case RV350_2D_DP_CNTL_XDIR_YDIR_YMAJOR:
        return r->dp_cntl_xy;
    case RV350_2D_DEFAULT_OFFSET:
        return r->default_offset;
    case RV350_2D_DEFAULT_PITCH:
        return r->default_pitch;
    case RV350_2D_DEFAULT_SC_BOTTOM_RIGHT:
        return r->default_sc_bottom_right;
    case RV350_2D_SC_TOP_LEFT:
        return r->sc_top_left;
    case RV350_2D_SC_BOTTOM_RIGHT:
        return r->sc_bottom_right;
    case RV350_2D_SRC_SC_BOTTOM_RIGHT:
        return r->src_sc_bottom_right;
    default:
        return 0;
    }
}

static void rv350_2d_store_reg(RV3502DRegs *r, uint32_t addr, uint32_t value)
{
    switch (addr) {
    case RV350_2D_DST_TILE:
        r->dst_tile = value;
        break;
    case RV350_2D_CLR_CMP_CNTL:
        r->clr_cmp_cntl = value;
        break;
    case RV350_2D_CLR_CMP_CLR_SRC:
        r->clr_cmp_src = value;
        break;
    case RV350_2D_CLR_CMP_CLR_DST:
        r->clr_cmp_dst = value;
        break;
    case RV350_2D_CLR_CMP_MASK:
        r->clr_cmp_mask = value;
        break;
    case RV350_2D_SRC_TILE:
        r->src_tile = value;
        break;
    case RV350_2D_DST_OFFSET:
        r->dst_offset = value & 0xfffffff0u;
        r->dst_packed = false;
        break;
    case RV350_2D_DST_PITCH:
        r->dst_pitch = value & 0x3fffu;
        r->dst_packed = false;
        break;
    case RV350_2D_DST_WIDTH:
        r->dst_width = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_DST_HEIGHT:
        r->dst_height = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_SRC_X:
        r->src_x = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_SRC_Y:
        r->src_y = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_DST_X:
        r->dst_x = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_DST_Y:
        r->dst_y = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_SRC_PITCH_OFFSET:
        r->src_pitch_offset = value;
        r->src_packed = true;
        break;
    case RV350_2D_DST_PITCH_OFFSET:
        r->dst_pitch_offset = value;
        r->dst_packed = true;
        break;
    case RV350_2D_SRC_Y_X:
        r->src_y_x = value;
        r->src_x = value & RV350_2D_COORD_MASK;
        r->src_y = (value >> 16) & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_DST_Y_X:
        r->dst_x = value & RV350_2D_COORD_MASK;
        r->dst_y = (value >> 16) & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_DST_HEIGHT_WIDTH:
        r->dst_width = value & RV350_2D_COORD_MASK;
        r->dst_height = (value >> 16) & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_DP_GUI_MASTER_CNTL:
        r->gui_master_cntl = value;
        if (!(value & RV350_2D_GMC_DST_CLIPPING)) {
            r->sc_left = r->sc_top = 0;
            r->sc_right = r->default_sc_bottom_right & RV350_2D_COORD_MASK;
            r->sc_bottom = (r->default_sc_bottom_right >> 16) &
                           RV350_2D_COORD_MASK;
        }
        /* DP_DATATYPE and DP_MIX are other views of the same state. */
        r->dp_datatype = (r->dp_datatype & ~0x00030f0fu) |
                         ((value >> 8) & 0xfu) |
                         (((value >> 4) & 0xfu) << 8) |
                         (((value >> 12) & 3u) << 16);
        r->dp_mix = (value & RV350_2D_GMC_ROP3_MASK) |
                    (((value >> 24) & 7u) << 8);
        break;
    case RV350_2D_DP_BRUSH_BKGD_CLR:
        r->brush_bg = value;
        break;
    case RV350_2D_DP_BRUSH_FRGD_CLR:
        r->brush_fg = value;
        break;
    case RV350_2D_DST_WIDTH_X:
        r->dst_width_x = value;
        r->dst_x = value & RV350_2D_COORD_MASK;
        r->dst_width = (value >> 16) & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_SRC_X_Y:
        r->src_x_y = value;
        r->src_y = value & RV350_2D_COORD_MASK;
        r->src_x = (value >> 16) & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_DST_X_Y:
        r->dst_x_y = value;
        r->dst_y = value & RV350_2D_COORD_MASK;
        r->dst_x = (value >> 16) & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_DST_WIDTH_HEIGHT:
        r->dst_width_height = value;
        r->dst_height = value & RV350_2D_COORD_MASK;
        r->dst_width = (value >> 16) & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_DST_WIDTH_X_INCY:
        r->dst_width_x_incy = value;
        break;
    case RV350_2D_DST_HEIGHT_Y:
        r->dst_height_y = value;
        break;
    case RV350_2D_SRC_OFFSET:
        r->src_offset = value;
        r->src_packed = false;
        break;
    case RV350_2D_SRC_PITCH:
        r->src_pitch = value;
        r->src_packed = false;
        break;
    case RV350_2D_DP_SRC_FRGD_CLR:
        r->src_fg = value;
        break;
    case RV350_2D_DP_SRC_BKGD_CLR:
        r->src_bg = value;
        break;
    case RV350_2D_SC_LEFT:
        r->sc_left = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_SC_RIGHT:
        r->sc_right = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_SC_TOP:
        r->sc_top = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_SC_BOTTOM:
        r->sc_bottom = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_SRC_SC_RIGHT:
        r->src_sc_right = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_SRC_SC_BOTTOM:
        r->src_sc_bottom = value & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_DP_CNTL:
        r->dp_cntl = value;
        r->dp_cntl_xy =
            (value & RV350_2D_DST_X_LEFT_TO_RIGHT ?
             RV350_2D_XY_X_LEFT_TO_RIGHT : 0) |
            (value & RV350_2D_DST_Y_TOP_TO_BOTTOM ?
             RV350_2D_XY_Y_TOP_TO_BOTTOM : 0);
        break;
    case RV350_2D_DP_DATATYPE:
        r->dp_datatype = value;
        r->gui_master_cntl = (r->gui_master_cntl &
                              ~(RV350_2D_GMC_DST_DATATYPE_MASK |
                                RV350_2D_GMC_BRUSH_DATATYPE_MASK |
                                RV350_2D_GMC_SRC_DATATYPE_MASK)) |
                             ((value & 0xfu) << 8) |
                             (((value >> 8) & 0xfu) << 4) |
                             (((value >> 16) & 3u) << 12);
        break;
    case RV350_2D_DP_MIX:
        r->dp_mix = value;
        r->gui_master_cntl = (r->gui_master_cntl &
                              ~(RV350_2D_GMC_ROP3_MASK |
                                RV350_2D_GMC_SRC_SOURCE_MASK)) |
                             (value & RV350_2D_GMC_ROP3_MASK) |
                             (((value >> 8) & 7u) << 24);
        break;
    case RV350_2D_DP_WRITE_MASK:
        r->write_mask = value;
        break;
    case RV350_2D_DP_CNTL_XDIR_YDIR_YMAJOR:
        r->dp_cntl_xy = value;
        r->dp_cntl = (r->dp_cntl & ~(RV350_2D_DST_X_LEFT_TO_RIGHT |
                                     RV350_2D_DST_Y_TOP_TO_BOTTOM)) |
                     (value & RV350_2D_XY_X_LEFT_TO_RIGHT ?
                      RV350_2D_DST_X_LEFT_TO_RIGHT : 0) |
                     (value & RV350_2D_XY_Y_TOP_TO_BOTTOM ?
                      RV350_2D_DST_Y_TOP_TO_BOTTOM : 0);
        break;
    case RV350_2D_DEFAULT_OFFSET:
        r->default_offset = value & 0xfffffff0u;
        break;
    case RV350_2D_DEFAULT_PITCH:
        r->default_pitch = value & 0x3fffu;
        break;
    case RV350_2D_DEFAULT_SC_BOTTOM_RIGHT:
        r->default_sc_bottom_right = value;
        break;
    case RV350_2D_SC_TOP_LEFT:
        r->sc_top_left = value;
        r->sc_left = value & RV350_2D_COORD_MASK;
        r->sc_top = (value >> 16) & RV350_2D_COORD_MASK;
        break;
    case RV350_2D_SC_BOTTOM_RIGHT:
        /* The packed bounds are exclusive, SC_RIGHT/SC_BOTTOM are inclusive. */
        r->sc_bottom_right = value;
        r->sc_right = MAX(value & RV350_2D_COORD_MASK, 1u) - 1;
        r->sc_bottom = MAX((value >> 16) & RV350_2D_COORD_MASK, 1u) - 1;
        break;
    case RV350_2D_SRC_SC_BOTTOM_RIGHT:
        r->src_sc_bottom_right = value;
        break;
    default:
        break;
    }
}

void rv350_2d_reset(struct RV350State *s)
{
    memset(&s->twod, 0, sizeof(s->twod));
}

uint32_t rv350_2d_read(struct RV350State *s, uint32_t addr)
{
    return rv350_2d_read_reg(&s->twod.regs, addr & ~3u);
}

static void rv350_2d_reject_fill(RV350State *s, const char *reason)
{
    s->twod.rejected++;
    qemu_log_mask(LOG_GUEST_ERROR,
                  "rv350-2d: rejecting fill: %s "
                  "(GUI_MASTER_CNTL=0x%08x DST_PITCH_OFFSET=0x%08x)\n",
                  reason, s->twod.regs.gui_master_cntl,
                  s->twod.regs.dst_pitch_offset);
}

static bool rv350_2d_format(unsigned datatype, unsigned *bypp, uint32_t *mask)
{
    switch (datatype) {
    case 2:                     /* 8BPP_CI */
    case 7:                     /* 8BPP_RGB: still one byte per pixel */
        *bypp = 1;
        *mask = 0x000000ffu;
        return true;
    case 3:                     /* 15BPP: stored in a 16-bit container */
        *bypp = 2;
        *mask = 0x0000ffffu;
        return true;
    case 4:                     /* 16BPP */
        *bypp = 2;
        *mask = 0x0000ffffu;
        return true;
    case 5:                     /* 24BPP */
        *bypp = 3;
        *mask = 0x00ffffffu;
        return true;
    case 6:                     /* 32BPP */
        *bypp = 4;
        *mask = 0xffffffffu;
        return true;
    default:
        return false;
    }
}

static void rv350_2d_default_surface(const RV3502DRegs *r, uint64_t *base,
                                     uint32_t *pitch, unsigned *tiled)
{
    if (r->default_pitch) {
        *base = r->default_offset & 0xfffffff0u;
        *pitch = r->default_pitch & 0x3fffu;
        *tiled = false;
    } else {
        /* R100 and later use the packed PITCH_OFFSET format at 0x16e0. */
        *base = (uint64_t)(r->default_offset & RV350_2D_OFFSET_MASK) << 10;
        *pitch = ((r->default_offset >> 22) & RV350_2D_PITCH_FIELD_MASK) * 64u;
        *tiled = (r->default_offset & RV350_2D_TILE_MASK) >> 30;
    }
}

static void rv350_2d_dst_surface(const RV3502DRegs *r, uint64_t *base,
                                 uint32_t *pitch, unsigned *tiled)
{
    if (r->dst_packed &&
        (r->gui_master_cntl & RV350_2D_GMC_DST_PITCH_OFFSET_CNTL)) {
        *base = (uint64_t)(r->dst_pitch_offset & RV350_2D_OFFSET_MASK) << 10;
        *pitch = ((r->dst_pitch_offset >> 22) & RV350_2D_PITCH_FIELD_MASK) *
                 64u;
        *tiled = (r->dst_pitch_offset & RV350_2D_TILE_MASK) >> 30;
    } else if (r->dst_offset || r->dst_pitch) {
        *base = r->dst_offset & 0xfffffff0u;
        *pitch = r->dst_pitch & 0x3fffu;
        *tiled = !!(r->dst_tile & 1u);
    } else {
        rv350_2d_default_surface(r, base, pitch, tiled);
    }
}

static uint64_t rv350_2d_pixel_addr(uint64_t base, uint32_t pitch,
                                    unsigned bypp, unsigned tiled,
                                    int64_t x, int64_t y)
{
    uint64_t off = base;

    if (!tiled) {
        return off + (uint64_t)y * pitch + (uint64_t)x * bypp;
    }

    if (!pitch || pitch % ((tiled & 2) ? 128 : 256)) {
        return off + (uint64_t)y * pitch + (uint64_t)x * bypp;
    }

    return off + rv350_tiled_offset(pitch, bypp, tiled & 1,
                                    !!(tiled & 2), x, y);
}

static uint32_t rv350_2d_load_pixel(const uint8_t *p, unsigned bypp)
{
    switch (bypp) {
    case 1:
        return ldub_p(p);
    case 2:
        return lduw_le_p(p);
    case 3:
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
               ((uint32_t)p[2] << 16);
    case 4:
        return ldl_le_p(p);
    default:
        return 0;
    }
}

static void rv350_2d_store_pixel(uint8_t *p, unsigned bypp, uint32_t value)
{
    switch (bypp) {
    case 1:
        stb_p(p, value);
        break;
    case 2:
        stw_le_p(p, value);
        break;
    case 3:
        p[0] = value;
        p[1] = value >> 8;
        p[2] = value >> 16;
        break;
    case 4:
        stl_le_p(p, value);
        break;
    default:
        break;
    }
}

static void rv350_2d_src_surface(const RV3502DRegs *r, uint64_t *base,
                                 uint32_t *pitch, unsigned *tiled)
{
    if (r->src_packed &&
        (r->gui_master_cntl & RV350_2D_GMC_SRC_PITCH_OFFSET_CNTL)) {
        *base = (uint64_t)(r->src_pitch_offset & RV350_2D_OFFSET_MASK) << 10;
        *pitch = ((r->src_pitch_offset >> 22) & RV350_2D_PITCH_FIELD_MASK) *
                 64u;
        *tiled = (r->src_pitch_offset & RV350_2D_TILE_MASK) >> 30;
    } else if (r->src_offset || r->src_pitch) {
        *base = r->src_offset & 0xfffffff0u;
        *pitch = r->src_pitch & 0x3fffu;
        *tiled = !!(r->src_tile & 1u);
    } else {
        rv350_2d_default_surface(r, base, pitch, tiled);
    }
}

static uint32_t rv350_2d_rop3(uint8_t rop, uint32_t pattern,
                              uint32_t source, uint32_t dest)
{
    uint32_t out = 0;
    unsigned bit;

    for (bit = 0; bit < 32; bit++) {
        unsigned index = (((pattern >> bit) & 1u) << 2) |
                         (((source >> bit) & 1u) << 1) |
                         ((dest >> bit) & 1u);

        if ((rop >> index) & 1u) {
            out |= 1u << bit;
        }
    }
    return out;
}

static bool rv350_2d_compare(unsigned func, uint32_t color, uint32_t key,
                             uint32_t mask)
{
    switch (func & 7u) {
    case 0:
        return false;
    case 1:
        return true;
    case 4:
        return (color & mask) == (key & mask);
    case 5:
        return (color & mask) != (key & mask);
    default:
        return false;
    }
}

static bool rv350_2d_color_pass(const RV3502DRegs *r, uint32_t src, uint32_t dst)
{
    bool source, dest;

    if (r->gui_master_cntl & RV350_2D_GMC_CLR_CMP_CNTL_DIS) {
        return true;
    }
    source = rv350_2d_compare(r->clr_cmp_cntl, src, r->clr_cmp_src,
                              r->clr_cmp_mask);
    dest = rv350_2d_compare(r->clr_cmp_cntl >> 8, dst, r->clr_cmp_dst,
                            r->clr_cmp_mask);
    switch ((r->clr_cmp_cntl >> 24) & 3u) {
    case 0:
        return !dest;
    case 1:
        return !source;
    case 2:
        return !(source && dest);
    default:
        return false;
    }
}

static void rv350_2d_reject_blit(RV350State *s, const char *reason)
{
    s->twod.rejected++;
    qemu_log_mask(LOG_GUEST_ERROR,
                  "rv350-2d: rejecting blit: %s "
                  "(GUI_MASTER_CNTL=0x%08x SRC_PITCH_OFFSET=0x%08x "
                  "DST_PITCH_OFFSET=0x%08x)\n",
                  reason, s->twod.regs.gui_master_cntl,
                  s->twod.regs.src_pitch_offset,
                  s->twod.regs.dst_pitch_offset);
}

static void rv350_2d_blit(RV350State *s)
{
    RV3502DRegs *r = &s->twod.regs;
    uint64_t src_base, dst_base;
    uint32_t src_pitch, dst_pitch, format_mask, write_mask, pattern;
    uint32_t rop;
    unsigned datatype, bypp, brush_type, src_datatype;
    unsigned src_tiled, dst_tiled;
    int64_t dx0, dy0, sx0, sy0, left, top, right, bottom;
    int64_t y;
    bool reverse;

    datatype = (r->gui_master_cntl >> RV350_2D_GMC_DST_DATATYPE_SHIFT) &
               (RV350_2D_GMC_DST_DATATYPE_MASK >>
                RV350_2D_GMC_DST_DATATYPE_SHIFT);
    if (!rv350_2d_format(datatype, &bypp, &format_mask)) {
        rv350_2d_reject_blit(s, "unsupported destination datatype");
        return;
    }
    src_datatype = (r->gui_master_cntl >> 12) & 3u;
    if (src_datatype != RV350_2D_GMC_SRC_DATATYPE_COLOR >> 12 &&
        src_datatype != 0 && src_datatype != 1) {
        rv350_2d_reject_blit(s, "unsupported source datatype");
        return;
    }
    if ((r->gui_master_cntl & RV350_2D_GMC_SRC_SOURCE_MASK) !=
        RV350_2D_GMC_SRC_SOURCE_MEMORY) {
        rv350_2d_reject_blit(s, "unsupported source selection");
        return;
    }
    if (r->gui_master_cntl & RV350_2D_GMC_3D_FCN_EN) {
        rv350_2d_reject_blit(s, "3D function enable is not supported");
        return;
    }
    if (r->gui_master_cntl & RV350_2D_GMC_LD_BRUSH_Y_X) {
        rv350_2d_reject_blit(s, "brush load is not supported");
        return;
    }

    rop = (r->gui_master_cntl >> RV350_2D_GMC_ROP3_SHIFT) & 0xffu;
    brush_type = (r->gui_master_cntl >> RV350_2D_GMC_BRUSH_SHIFT) & 0xfu;
    if (brush_type == (RV350_2D_GMC_BRUSH_SOLID_COLOR >>
                       RV350_2D_GMC_BRUSH_SHIFT)) {
        pattern = r->brush_fg & format_mask;
    } else if (brush_type == (RV350_2D_GMC_BRUSH_NONE >>
                              RV350_2D_GMC_BRUSH_SHIFT)) {
        pattern = 0;
    } else {
        rv350_2d_reject_blit(s, "unsupported brush datatype");
        return;
    }

    rv350_2d_src_surface(r, &src_base, &src_pitch, &src_tiled);
    rv350_2d_dst_surface(r, &dst_base, &dst_pitch, &dst_tiled);
    if (!src_pitch || !dst_pitch) {
        rv350_2d_reject_blit(s, "zero pitch");
        return;
    }
    if (!r->dst_width || !r->dst_height) {
        return;
    }

    dx0 = r->dst_x;
    dy0 = r->dst_y;
    sx0 = r->src_x;
    sy0 = r->src_y;
    if (!(r->dp_cntl & RV350_2D_DST_X_LEFT_TO_RIGHT)) {
        dx0 = (int64_t)r->dst_x + 1 - (int64_t)r->dst_width;
        sx0 = (int64_t)r->src_x + 1 - (int64_t)r->dst_width;
    }
    if (!(r->dp_cntl & RV350_2D_DST_Y_TOP_TO_BOTTOM)) {
        dy0 = (int64_t)r->dst_y + 1 - (int64_t)r->dst_height;
        sy0 = (int64_t)r->src_y + 1 - (int64_t)r->dst_height;
    }

    left = MAX(dx0, (int64_t)r->sc_left);
    top = MAX(dy0, (int64_t)r->sc_top);
    right = MIN(dx0 + (int64_t)r->dst_width - 1, (int64_t)r->sc_right);
    bottom = MIN(dy0 + (int64_t)r->dst_height - 1, (int64_t)r->sc_bottom);
    if (s->debug) {
        qemu_log_mask(LOG_UNIMP, "rv350-2d-blit: src=%" PRIx64
                      "/%u/%u dst=%" PRIx64 "/%u/%u clip=%" PRId64
                      ",%" PRId64 "-%" PRId64 ",%" PRId64 "\n",
                      src_base, src_pitch, src_tiled, dst_base, dst_pitch,
                      dst_tiled, left, top, right, bottom);
    }
    if (left > right || top > bottom) {
        return;
    }

    write_mask = (r->gui_master_cntl & RV350_2D_GMC_WR_MSK_DIS) ?
                 format_mask : (r->write_mask & format_mask);

    for (y = top; y <= bottom; y++) {
        int64_t x;

        for (x = left; x <= right; x++) {
            int64_t sx = sx0 + (x - dx0);
            int64_t sy = sy0 + (y - dy0);
            uint8_t probe[4];
            uint64_t saddr;

            if (src_datatype == 3) {
                saddr = rv350_2d_pixel_addr(src_base, src_pitch, bypp,
                                            src_tiled, sx, sy);
            } else {
                if (sx < 0 || src_tiled) {
                    rv350_2d_reject_blit(s, "invalid monochrome source");
                    return;
                }
                saddr = src_base + (uint64_t)sy * src_pitch +
                        (uint64_t)(sx >> 3);
            }

            if (rv350_gpu_read(s, saddr, probe,
                               src_datatype == 3 ? bypp : 1) != 0 ||
                rv350_gpu_read(s, rv350_2d_pixel_addr(dst_base, dst_pitch,
                                                      bypp, dst_tiled,
                                                      x, y), probe,
                               bypp) != 0) {
                rv350_2d_reject_blit(s, "source or destination outside VRAM");
                return;
            }
        }
    }

    reverse = (src_base == dst_base && top > sy0);

    for (y = reverse ? bottom : top; reverse ? y >= top : y <= bottom;
         y += reverse ? -1 : 1) {
        int64_t x;

        for (x = left; x <= right; x++) {
            int64_t sx = sx0 + (x - dx0);
            int64_t sy = sy0 + (y - dy0);
            uint64_t saddr;
            uint64_t daddr = rv350_2d_pixel_addr(dst_base, dst_pitch, bypp,
                                                 dst_tiled, x, y);
            uint8_t sbuf[4], dbuf[4];
            uint32_t source, dest, out, value;

            if (src_datatype == 3) {
                saddr = rv350_2d_pixel_addr(src_base, src_pitch, bypp,
                                            src_tiled, sx, sy);
            } else {
                if (sx < 0 || src_tiled) {
                    rv350_2d_reject_blit(s, "invalid monochrome source");
                    return;
                }
                saddr = src_base + (uint64_t)sy * src_pitch +
                        (uint64_t)(sx >> 3);
            }

            if (rv350_gpu_read(s, saddr, sbuf,
                               src_datatype == 3 ? bypp : 1) != 0 ||
                rv350_gpu_read(s, daddr, dbuf, bypp) != 0) {
                rv350_2d_reject_blit(s, "source or destination outside VRAM");
                return;
            }
            if (src_datatype == 3) {
                source = rv350_2d_load_pixel(sbuf, bypp);
            } else {
                unsigned bit = (sbuf[0] >> (7 - (sx & 7))) & 1u;
                source = bit ? r->src_fg : r->src_bg;
            }
            dest = rv350_2d_load_pixel(dbuf, bypp);
            if (!rv350_2d_color_pass(r, source, dest)) {
                continue;
            }
            out = rv350_2d_rop3(rop, pattern, source, dest) & format_mask;
            value = (dest & ~write_mask) | (out & write_mask);
            rv350_2d_store_pixel(dbuf, bypp, value);
            if (rv350_gpu_write(s, daddr, dbuf, bypp) != 0) {
                rv350_2d_reject_blit(s, "destination write failed");
                return;
            }
        }
    }

    s->twod.blits++;
}
static void rv350_2d_fill(RV350State *s);

static void rv350_2d_execute(RV350State *s)
{
    RV3502DRegs *r = &s->twod.regs;
    uint32_t rop = (r->gui_master_cntl >> RV350_2D_GMC_ROP3_SHIFT) & 0xffu;

    if (s->debug) {
        qemu_log_mask(LOG_UNIMP, "rv350-2d-exec: ctl=%08x srcpo=%08x "
                      "dstpo=%08x src=%u,%u dst=%u,%u size=%ux%u\n",
                      r->gui_master_cntl, r->src_pitch_offset,
                      r->dst_pitch_offset, r->src_x, r->src_y,
                      r->dst_x, r->dst_y, r->dst_width, r->dst_height);
    }
    if ((r->gui_master_cntl & RV350_2D_GMC_SRC_SOURCE_MASK) ==
        RV350_2D_GMC_SRC_SOURCE_HOST_DATA) {
        s->twod.host_pos = 0;
        s->twod.host_active = r->dst_width && r->dst_height;
        return;
    }

    s->twod.host_active = false;

    if (rop != RV350_2D_ROP3_PATCOPY &&
        rop != RV350_2D_ROP3_BLACKNESS &&
        rop != RV350_2D_ROP3_WHITENESS) {
        rv350_2d_blit(s);
        return;
    }

    rv350_2d_fill(s);
}

static void rv350_2d_fill(RV350State *s)
{
    RV3502DRegs *r = &s->twod.regs;
    uint64_t base;
    uint32_t pitch, format_mask, write_mask, fill, rop;
    unsigned datatype, bypp, brush_type;
    int64_t x0, y0, left, top, right, bottom, y;
    unsigned tiled;

    datatype = (r->gui_master_cntl >> RV350_2D_GMC_DST_DATATYPE_SHIFT) &
               (RV350_2D_GMC_DST_DATATYPE_MASK >>
                RV350_2D_GMC_DST_DATATYPE_SHIFT);
    if (!rv350_2d_format(datatype, &bypp, &format_mask)) {
        rv350_2d_reject_fill(s, "unsupported destination datatype");
        return;
    }

    rop = (r->gui_master_cntl >> RV350_2D_GMC_ROP3_SHIFT) & 0xffu;
    if (rop != RV350_2D_ROP3_PATCOPY &&
        rop != RV350_2D_ROP3_BLACKNESS &&
        rop != RV350_2D_ROP3_WHITENESS) {
        rv350_2d_reject_fill(s, "unsupported ROP3");
        return;
    }

    brush_type = (r->gui_master_cntl >> RV350_2D_GMC_BRUSH_SHIFT) & 0xfu;
    if (brush_type != (RV350_2D_GMC_BRUSH_SOLID_COLOR >>
                       RV350_2D_GMC_BRUSH_SHIFT) &&
        brush_type != (RV350_2D_GMC_BRUSH_NONE >>
                       RV350_2D_GMC_BRUSH_SHIFT)) {
        rv350_2d_reject_fill(s, "unsupported brush datatype");
        return;
    }
    if (rop == RV350_2D_ROP3_PATCOPY &&
        brush_type != (RV350_2D_GMC_BRUSH_SOLID_COLOR >>
                       RV350_2D_GMC_BRUSH_SHIFT)) {
        rv350_2d_reject_fill(s, "PATCOPY without solid brush");
        return;
    }
    if (r->gui_master_cntl & RV350_2D_GMC_3D_FCN_EN) {
        rv350_2d_reject_fill(s, "3D function enable is not supported");
        return;
    }
    if (r->gui_master_cntl & RV350_2D_GMC_LD_BRUSH_Y_X) {
        rv350_2d_reject_fill(s, "brush load is not supported");
        return;
    }

    rv350_2d_dst_surface(r, &base, &pitch, &tiled);
    if (!pitch) {
        rv350_2d_reject_fill(s, "zero destination pitch");
        return;
    }
    if (!r->dst_width || !r->dst_height) {
        return;
    }

    x0 = r->dst_x;
    y0 = r->dst_y;
    if (!(r->dp_cntl & RV350_2D_DST_X_LEFT_TO_RIGHT)) {
        x0 = (int64_t)r->dst_x + 1 - (int64_t)r->dst_width;
    }
    if (!(r->dp_cntl & RV350_2D_DST_Y_TOP_TO_BOTTOM)) {
        y0 = (int64_t)r->dst_y + 1 - (int64_t)r->dst_height;
    }

    left = MAX(x0, (int64_t)r->sc_left);
    top = MAX(y0, (int64_t)r->sc_top);
    right = MIN(x0 + (int64_t)r->dst_width - 1, (int64_t)r->sc_right);
    bottom = MIN(y0 + (int64_t)r->dst_height - 1, (int64_t)r->sc_bottom);
    if (left > right || top > bottom) {
        return;
    }

    write_mask = (r->gui_master_cntl & RV350_2D_GMC_WR_MSK_DIS) ?
                 format_mask : (r->write_mask & format_mask);

    switch (rop) {
    case RV350_2D_ROP3_PATCOPY:
        fill = r->brush_fg & format_mask;
        break;
    case RV350_2D_ROP3_BLACKNESS:
        fill = 0;
        break;
    default:
        fill = format_mask;
        break;
    }

    for (y = top; y <= bottom; y++) {
        int64_t x;

        for (x = left; x <= right; x++) {
            uint8_t probe[4];

            if (rv350_gpu_read(s, rv350_2d_pixel_addr(base, pitch, bypp,
                                                      tiled, x, y),
                               probe, bypp) != 0) {
                rv350_2d_reject_fill(s, "destination outside VRAM");
                return;
            }
        }
    }

    for (y = top; y <= bottom; y++) {
        int64_t x;

        for (x = left; x <= right; x++) {
            uint64_t addr = rv350_2d_pixel_addr(base, pitch, bypp, tiled,
                                                x, y);
            uint8_t buf[4];
            uint32_t old, value;

            if (rv350_gpu_read(s, addr, buf, bypp) != 0) {
                rv350_2d_reject_fill(s, "destination outside VRAM");
                return;
            }
            old = rv350_2d_load_pixel(buf, bypp);
            value = (old & ~write_mask) | (fill & write_mask);
            rv350_2d_store_pixel(buf, bypp, value);
            if (rv350_gpu_write(s, addr, buf, bypp) != 0) {
                rv350_2d_reject_fill(s, "destination write failed");
                return;
            }
        }
    }

    s->twod.fills++;
}
/* Catalyst streams colour uploads using repeated packet-0 writes here. */
static void rv350_2d_host_stream(RV350State *s, uint32_t data)
{
    RV3502DRegs *r = &s->twod.regs;
    uint32_t gmc = r->gui_master_cntl;
    unsigned bypp, packed_tile;
    uint32_t mask, pitch, stride, write_mask;
    uint64_t base, total;

    if (!s->twod.host_active) {
        return;
    }
    if (((gmc >> 12) & 3u) != 3 ||
        !rv350_2d_format((gmc >> 8) & 0xfu, &bypp, &mask) || bypp == 3) {
        s->twod.host_active = false;
        rv350_2d_reject_blit(s, "unsupported streaming host format");
        return;
    }
    rv350_2d_dst_surface(r, &base, &pitch, &packed_tile);
    stride = ROUND_UP(r->dst_width * bypp, 4);
    total = (uint64_t)stride * r->dst_height;
    write_mask = (gmc & RV350_2D_GMC_WR_MSK_DIS) ? mask : r->write_mask & mask;
    for (unsigned byte = 0; byte < 4 && s->twod.host_pos < total;
         byte += bypp, s->twod.host_pos += bypp) {
        uint32_t x = (s->twod.host_pos % stride) / bypp;
        uint32_t y = s->twod.host_pos / stride;
        unsigned dx = r->dst_x + x, dy = r->dst_y + y;
        uint64_t address;
        uint8_t raw[4];
        uint32_t old, value;

        if (x >= r->dst_width || dx < r->sc_left || dx > r->sc_right ||
            dy < r->sc_top || dy > r->sc_bottom) {
            continue;
        }
        if (r->dst_packed) {
            address = rv350_2d_pixel_addr(base, pitch, bypp, packed_tile, dx, dy);
        } else {
            unsigned micro = (r->dst_tile & 2) ?
                             ((r->dst_tile & 4) ? 2 : 1) : 0;

            address = base + rv350_tiled_offset(pitch, bypp, r->dst_tile & 1,
                                                micro, dx, dy);
        }
        if (!pitch || rv350_gpu_read(s, address, raw, bypp) != 0) {
            s->twod.host_active = false;
            rv350_2d_reject_blit(s, "invalid streaming host destination");
            return;
        }
        old = rv350_2d_load_pixel(raw, bypp);
        value = rv350_2d_rop3((gmc >> 16) & 0xffu, r->brush_fg,
                             data >> (8 * byte), old);
        value = (old & ~write_mask) | (value & write_mask);
        rv350_2d_store_pixel(raw, bypp, value);
        if (rv350_gpu_write(s, address, raw, bypp) != 0) {
            s->twod.host_active = false;
            rv350_2d_reject_blit(s, "streaming host destination write failed");
            return;
        }
    }
    if (s->twod.host_pos == total) {
        s->twod.host_active = false;
        s->twod.blits++;
    }
}

void rv350_2d_write(struct RV350State *s, uint32_t addr, uint64_t value,
                    unsigned size)
{
    uint32_t reg = addr & ~3u;
    uint32_t merged;

    if (addr == RV350_2D_HOST_DATA_PORT && size == 4) {
        rv350_2d_host_stream(s, value);
        return;
    }

    if (size != 1 && size != 2 && size != 4) {
        return;
    }
    if ((addr & 3u) + size > 4) {
        return;
    }

    if (size == 4 && !(addr & 3u)) {
        merged = value;
    } else {
        unsigned shift = (addr & 3u) * 8;
        uint64_t mask = size == 1 ? 0xffu : size == 2 ? 0xffffu :
                        0xffffffffu;
        uint32_t old = rv350_2d_read(s, reg);

        merged = (old & ~((uint32_t)mask << shift)) |
                 (((uint32_t)value & (uint32_t)mask) << shift);
    }

    rv350_2d_store_reg(&s->twod.regs, reg, merged);

    /*
     * The legacy 2D engine exposes several equivalent command triggers.  A
     * driver may end a command by writing DST_WIDTH, DST_HEIGHT_WIDTH,
     * DST_WIDTH_X or DST_WIDTH_HEIGHT; all four are handled here.  Registers
     * that only carry state (DST_HEIGHT, source coordinates, etc.) do not
     * trigger by themselves.
     */
    if (size == 4 && !(addr & 3u) &&
        (reg == RV350_2D_DST_WIDTH ||
         reg == RV350_2D_DST_HEIGHT_WIDTH ||
         reg == RV350_2D_DST_WIDTH_X ||
         reg == RV350_2D_DST_WIDTH_HEIGHT)) {
        rv350_2d_execute(s);
        rv350_signal_gui_idle(s);
    }
}

/*
 * GUI packets start with DP_GUI_MASTER_CNTL, whose low bits select which
 * optional setup dwords follow.  Returns the index of the first dword after
 * the setup, or 0 if the packet is truncated or uses an unsupported brush.
 */
static uint32_t rv350_2d_cp_setup(RV350State *s, const uint32_t *p,
                                  uint32_t count)
{
    uint32_t gmc, brush, i = 1, need = 1;

    if (!count) {
        return 0;
    }
    gmc = p[0];
    brush = (gmc >> RV350_2D_GMC_BRUSH_SHIFT) & 0xfu;
    need += !!(gmc & RV350_2D_GMC_SRC_PITCH_OFFSET_CNTL) +
            !!(gmc & RV350_2D_GMC_DST_PITCH_OFFSET_CNTL) +
            !!(gmc & RV350_2D_GMC_SRC_CLIPPING) +
            2 * !!(gmc & RV350_2D_GMC_DST_CLIPPING) + (brush == 13);
    if (count < need || (brush != 13 && brush != 15)) {
        uint32_t j;

        qemu_log_mask(LOG_UNIMP, "rv350-2d: unsupported packet setup "
                      "0x%08x (%u dwords):", gmc, count);
        for (j = 0; j < MIN(count, 12u); j++) {
            qemu_log_mask(LOG_UNIMP, " %08x", p[j]);
        }
        qemu_log_mask(LOG_UNIMP, "\n");
        return 0;
    }

    rv350_2d_write(s, RV350_2D_DP_GUI_MASTER_CNTL, gmc, 4);
    if (gmc & RV350_2D_GMC_SRC_PITCH_OFFSET_CNTL) {
        rv350_2d_write(s, RV350_2D_SRC_PITCH_OFFSET, p[i++], 4);
    }
    if (gmc & RV350_2D_GMC_DST_PITCH_OFFSET_CNTL) {
        rv350_2d_write(s, RV350_2D_DST_PITCH_OFFSET, p[i++], 4);
    }
    if (gmc & RV350_2D_GMC_SRC_CLIPPING) {
        rv350_2d_write(s, RV350_2D_SRC_SC_BOTTOM_RIGHT, p[i++], 4);
    }
    if (gmc & RV350_2D_GMC_DST_CLIPPING) {
        rv350_2d_write(s, RV350_2D_SC_TOP_LEFT, p[i++], 4);
        rv350_2d_write(s, RV350_2D_SC_BOTTOM_RIGHT, p[i++], 4);
    } else {
        rv350_2d_write(s, RV350_2D_SC_TOP_LEFT, 0, 4);
        rv350_2d_write(s, RV350_2D_SC_BOTTOM_RIGHT, 0x1fff1fff, 4);
    }
    if (brush == 13) {
        rv350_2d_write(s, RV350_2D_DP_BRUSH_FRGD_CLR, p[i++], 4);
    }
    rv350_2d_write(s, RV350_2D_DP_CNTL,
                   RV350_2D_DST_X_LEFT_TO_RIGHT |
                   RV350_2D_DST_Y_TOP_TO_BOTTOM, 4);
    return i;
}

static void rv350_2d_host_pixels(RV350State *s, uint32_t xy, uint32_t size,
                                 const uint8_t *data, uint32_t dwords,
                                 bool packed)
{
    RV3502DRegs *r = &s->twod.regs;
    uint32_t gmc = r->gui_master_cntl;
    uint32_t src = (gmc & RV350_2D_GMC_SRC_DATATYPE_MASK) >> 12;
    uint32_t x0 = xy & 0xffffu, y0 = xy >> 16;
    uint32_t w = size & 0xffffu, h = size >> 16;
    uint32_t x, y, mask, stride, write_mask;
    uint8_t rop = (gmc >> RV350_2D_GMC_ROP3_SHIFT) & 0xffu;
    uint64_t base;
    uint32_t pitch;
    unsigned bypp;
    unsigned tiled;

    if (!w || !h) {
        return;
    }
    if (src == 2 || (packed && src == 3) ||
        !rv350_2d_format((gmc >> 8) & 0xfu, &bypp, &mask)) {
        rv350_2d_reject_blit(s, "unsupported host data blit");
        return;
    }
    /* HOST_BYTEALIGN uses byte rows; glyph rows are bit packed. */
    stride = src == 3 ? w * bypp * 8 : w;
    if (!packed) {
        unsigned align = ((gmc >> 24) & 7u) == 4 ? 8 : 32;

        stride = ROUND_UP(stride, align);
    }
    rv350_2d_dst_surface(r, &base, &pitch, &tiled);
    write_mask = (gmc & RV350_2D_GMC_WR_MSK_DIS) ? mask :
                 (r->write_mask & mask);
    if (!pitch || (uint64_t)stride * h > (uint64_t)dwords * 32) {
        rv350_2d_reject_blit(s, "truncated host data");
        return;
    }
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            uint8_t pixel[4];
            uint8_t dest_raw[4];
            uint64_t address;
            uint32_t source, dest, value;
            const uint8_t *p;

            if (x0 + x < r->sc_left || x0 + x > r->sc_right ||
                y0 + y < r->sc_top || y0 + y > r->sc_bottom) {
                continue;
            }
            if (src == 3) {
                p = data + (size_t)y * (stride / 8) + x * bypp;
            } else {
                uint32_t bit = y * stride + x;
                uint32_t shift = (gmc & RV350_2D_GMC_BYTE_LSB_TO_MSB) ?
                                 (bit & 7) : (7 - (bit & 7));
                bool fg = (data[bit / 8] >> shift) & 1;

                if (!fg && src == 1) {
                    continue; /* Leave the background untouched. */
                }
                rv350_2d_store_pixel(pixel, bypp, fg ? r->src_fg : r->src_bg);
                p = pixel;
            }
            address = rv350_2d_pixel_addr(base, pitch, bypp, tiled,
                                         x0 + x, y0 + y);
            if (rv350_gpu_read(s, address, dest_raw, bypp) != 0) {
                rv350_2d_reject_blit(s, "host data destination read failed");
                return;
            }
            source = rv350_2d_load_pixel(p, bypp);
            dest = rv350_2d_load_pixel(dest_raw, bypp);
            value = rv350_2d_rop3(rop, r->brush_fg, source, dest);
            value = (dest & ~write_mask) | (value & write_mask);
            rv350_2d_store_pixel(dest_raw, bypp, value);
            if (rv350_gpu_write(s, address, dest_raw, bypp) != 0) {
                rv350_2d_reject_blit(s, "host data destination write failed");
                return;
            }
        }
    }
    s->twod.blits++;
}

void rv350_2d_cp_packet(RV350State *s, uint32_t op,
                        const uint32_t *payload, uint32_t count)
{
    uint32_t i;

    switch (op) {
    case 0x19:                  /* Packed glyph, using prior HOSTDATA setup */
        if (count >= 2) {
            rv350_2d_host_pixels(s, payload[0], payload[1],
                                 (const uint8_t *)&payload[2], count - 2, true);
        }
        break;
    case 0x1e:                  /* SET_SCISSORS */
        if (count >= 2) {
            rv350_2d_write(s, RV350_2D_SC_TOP_LEFT, payload[0], 4);
            rv350_2d_write(s, RV350_2D_SC_BOTTOM_RIGHT, payload[1], 4);
        }
        break;
    case 0x94:                  /* HOSTDATA_BLT */
        i = rv350_2d_cp_setup(s, payload, count);
        if (i && count >= i + 5 && payload[i + 4] <= count - i - 5) {
            s->twod.regs.src_fg = payload[i];
            s->twod.regs.src_bg = payload[i + 1];
            rv350_2d_host_pixels(s, payload[i + 2], payload[i + 3],
                                 (const uint8_t *)&payload[i + 5],
                                 payload[i + 4], false);
        }
        break;
    case 0x9a:                  /* PAINT_MULTI: X:Y, W:H per rectangle */
        i = rv350_2d_cp_setup(s, payload, count);
        for (; i && i + 2 <= count; i += 2) {
            rv350_2d_write(s, RV350_2D_DST_X_Y, payload[i], 4);
            rv350_2d_write(s, RV350_2D_DST_WIDTH_HEIGHT, payload[i + 1], 4);
        }
        break;
    case 0x9b:                  /* BITBLT_MULTI: source, destination, size */
        i = rv350_2d_cp_setup(s, payload, count);
        for (; i && i + 3 <= count; i += 3) {
            rv350_2d_write(s, RV350_2D_SRC_X_Y, payload[i], 4);
            rv350_2d_write(s, RV350_2D_DST_X_Y, payload[i + 1], 4);
            rv350_2d_write(s, RV350_2D_DST_WIDTH_HEIGHT, payload[i + 2], 4);
        }
        break;
    case 0x9c:                  /* TRANS_BITBLT: compare state, then rectangle */
        i = rv350_2d_cp_setup(s, payload, count);
        if (i && count >= i + 6) {
            rv350_2d_write(s, RV350_2D_CLR_CMP_CNTL, payload[i++], 4);
            rv350_2d_write(s, RV350_2D_CLR_CMP_CLR_SRC, payload[i++], 4);
            rv350_2d_write(s, RV350_2D_CLR_CMP_CLR_DST, payload[i++], 4);
            rv350_2d_write(s, RV350_2D_SRC_X_Y, payload[i++], 4);
            rv350_2d_write(s, RV350_2D_DST_X_Y, payload[i++], 4);
            rv350_2d_write(s, RV350_2D_DST_WIDTH_HEIGHT, payload[i], 4);
        }
        break;
    default:
        qemu_log_mask(LOG_UNIMP, "rv350-2d: unsupported packet 0x%02x "
                      "(%u dwords):", op, count);
        for (i = 0; i < MIN(count, 12u); i++) {
            qemu_log_mask(LOG_UNIMP, " %08x", payload[i]);
        }
        qemu_log_mask(LOG_UNIMP, "\n");
        break;
    }
}
