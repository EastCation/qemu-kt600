/*
 * ATI RV350 texture address, format and sampling foundation.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_RV350_TEX_H
#define HW_DISPLAY_RV350_TEX_H

#include <stdbool.h>
#include <stdint.h>

struct RV350State;

bool rv350_tex_sample(struct RV350State *s, unsigned unit, const float coord[4],
                      float out[4]);
bool rv350_tex_sample_lod(struct RV350State *s, unsigned unit,
                          const float coord[4], float lod, float out[4]);
bool rv350_tex_format_supported(uint32_t format);

#endif /* HW_DISPLAY_RV350_TEX_H */
