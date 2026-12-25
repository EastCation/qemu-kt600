/*
 * ATI RV350 2D engine register state
 *
 * This is a small, explicit register file for the legacy GUI 2D block.
 * Phase 3.5A implements solid fill only; the remaining registers are kept
 * for guest readback and for later BitBLT work.
 *
 * Register offsets and bit positions come from the Linux DRM radeon_reg.h
 * definitions.  Behaviour that is not backed by those definitions or by the
 * r100 2D programming sequence is intentionally not modelled.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_RV350_2D_H
#define HW_DISPLAY_RV350_2D_H

#include <stdbool.h>
#include <stdint.h>

struct RV350State;

typedef struct RV3502DRegs {
    uint32_t dst_offset;
    uint32_t dst_pitch;
    uint32_t dst_pitch_offset;
    uint32_t dst_tile;
    uint32_t src_tile;
    bool dst_packed;
    bool src_packed;
    uint32_t dst_x;
    uint32_t dst_y;
    uint32_t dst_width;
    uint32_t dst_height;
    uint32_t gui_master_cntl;
    uint32_t brush_fg;
    uint32_t brush_bg;
    uint32_t write_mask;
    uint32_t clr_cmp_cntl;
    uint32_t clr_cmp_src;
    uint32_t clr_cmp_dst;
    uint32_t clr_cmp_mask;
    uint32_t dp_cntl;
    uint32_t sc_left;
    uint32_t sc_right;
    uint32_t sc_top;
    uint32_t sc_bottom;
    uint32_t default_offset;
    uint32_t default_pitch;
    uint32_t default_sc_bottom_right;

    /* Stored for guest readback only in Phase 3.5A. */
    uint32_t src_offset;
    uint32_t src_pitch;
    uint32_t src_pitch_offset;
    uint32_t src_x;
    uint32_t src_y;
    uint32_t src_y_x;
    uint32_t src_x_y;
    uint32_t src_fg;
    uint32_t src_bg;
    uint32_t src_sc_right;
    uint32_t src_sc_bottom;
    uint32_t src_sc_bottom_right;
    uint32_t dst_x_y;
    uint32_t dst_width_x;
    uint32_t dst_width_x_incy;
    uint32_t dst_height_y;
    uint32_t dst_width_height;
    uint32_t dp_datatype;
    uint32_t dp_mix;
    uint32_t dp_cntl_xy;
    uint32_t sc_top_left;
    uint32_t sc_bottom_right;
} RV3502DRegs;

typedef struct RV3502DState {
    RV3502DRegs regs;
    uint64_t fills;
    uint64_t blits;
    uint64_t rejected;
    uint64_t host_pos;
    bool host_active;
} RV3502DState;

void rv350_2d_reset(struct RV350State *s);
bool rv350_2d_is_reg(uint32_t addr);
uint32_t rv350_2d_read(struct RV350State *s, uint32_t addr);
void rv350_2d_write(struct RV350State *s, uint32_t addr, uint64_t value,
                    unsigned size);
void rv350_2d_cp_packet(struct RV350State *s, uint32_t op,
                        const uint32_t *payload, uint32_t count);

#endif /* HW_DISPLAY_RV350_2D_H */
