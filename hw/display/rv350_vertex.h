/*
 * ATI RV350 vertex fetch, vertex program and primitive assembly foundation.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_RV350_VERTEX_H
#define HW_DISPLAY_RV350_VERTEX_H

#include <stdbool.h>
#include <stdint.h>

struct RV350State;

#define RV350_3D_MAX_VARRAYS    16
#define RV350_3D_MAX_TEXCOORD   8
#define RV350_3D_MAX_COLORS     4
#define RV350_3D_MAX_INPUTS     32
#define RV350_3D_MAX_TEMPS      128
#define RV350_3D_MAX_OUTPUTS    32
#define RV350_3D_MAX_PVS_OPCODES 512

typedef struct RV3503DVertexArray {
    uint32_t addr;
    uint32_t size_dw;
    uint32_t stride_dw;
} RV3503DVertexArray;

typedef struct RV3503DVertex {
    float pos[4];
    float rhw;
    float color[RV350_3D_MAX_COLORS][4];
    float tex[RV350_3D_MAX_TEXCOORD][4];
    float psize;
} RV3503DVertex;

typedef struct RV3503DVertexSetup {
    bool tcl;
    uint32_t stream[RV350_3D_MAX_VARRAYS];
    uint32_t ext[RV350_3D_MAX_VARRAYS];
    unsigned nstreams;
    uint32_t pvs_first;
    uint32_t pvs_last;
    uint32_t const_base;
} RV3503DVertexSetup;

void rv350_vertex_setup(struct RV350State *s, RV3503DVertexSetup *vs);
bool rv350_vertex_fetch(struct RV350State *s, const RV3503DVertexSetup *vs,
                        uint32_t index, const uint32_t *imm,
                        uint32_t imm_dwords, RV3503DVertex *out);
void rv350_vertex_viewport(struct RV350State *s, RV3503DVertex *v);

#endif /* HW_DISPLAY_RV350_VERTEX_H */
