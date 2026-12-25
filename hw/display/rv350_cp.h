/*
 * ATI RV350 command processor and PM4 decoder
 *
 * The CP is implemented synchronously: a guest write to CP_RB_WPTR drains
 * the primary ring, and a write to CP_IB_BUFSZ drains one indirect buffer.
 * Packet 0 register writes are forwarded to the normal MMIO dispatcher so
 * the 2D and 3D blocks see exactly the same register semantics as direct
 * guest MMIO writes.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_RV350_CP_H
#define HW_DISPLAY_RV350_CP_H

#include <stdbool.h>
#include <stdint.h>

struct RV350State;

typedef struct RV350CPState {
    uint64_t packets;
    uint64_t dwords;
    uint64_t faults;
    uint64_t unknown_packets;
    uint64_t indirect_buffers;
    unsigned resync_index;
    bool resync_pending;
    bool busy;
    bool executing;
    bool in_ib;
} RV350CPState;

void rv350_cp_reset(struct RV350State *s);
void rv350_cp_wptr_write(struct RV350State *s);
void rv350_cp_ib_write(struct RV350State *s);

#endif /* HW_DISPLAY_RV350_CP_H */
