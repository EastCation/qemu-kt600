/*
 * ATI RV350 fragment and per-pixel processing foundation.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_RV350_PIXEL_H
#define HW_DISPLAY_RV350_PIXEL_H

#include <stdbool.h>
#include <stdint.h>

struct RV350State;

typedef struct RV3503DFragmentInput {
    float color[4][4];
    float tex[8][4];
    unsigned tex_count[8];
    unsigned color_count;
} RV3503DFragmentInput;

typedef struct RV3503DFragmentOutput {
    float color[4];
    float depth;
    bool depth_written;
    bool discard;
} RV3503DFragmentOutput;

void rv350_fragment_run(struct RV350State *s, const RV3503DFragmentInput *in,
                        RV3503DFragmentOutput *out);
bool rv350_pixel_write(struct RV350State *s, int x, int y, const float rgba[4],
                       float z, bool front);
bool rv350_pixel_rt_supported(struct RV350State *s);
bool rv350_pixel_rt_info(struct RV350State *s, uint32_t *base, uint32_t *pitch,
                         uint32_t *format, unsigned *bpp);

#endif /* HW_DISPLAY_RV350_PIXEL_H */
