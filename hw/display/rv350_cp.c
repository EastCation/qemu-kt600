/*
 * ATI RV350 command processor and PM4 decoder
 *
 * The command stream is drained synchronously from the primary ring and
 * from one level of indirect buffer.  PM4 packet formats follow the Radeon
 * R100-R500 definitions shared by Linux DRM and Mesa; unsupported packet
 * types are reported and never silently executed.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "rv350.h"
#include "rv350_regs.h"
#include "rv350_cp.h"
#include "rv350_3d.h"
#include "rv350_2d.h"
#include "qemu/log.h"

#define RV350_CP_CSQ_MODE_SHIFT      28
#define RV350_CP_RB_BUFSZ_MASK       0x3fu
#define RV350_CP_RB_NO_UPDATE        (1u << 27)
#define RV350_CP_IB_MAX_DWORDS       (1u << 20)

#define RV350_PM4_TYPE(h)            (((h) >> 30) & 3u)
#define RV350_PM4_COUNT(h)           ((((h) >> 16) & 0x3fffu) + 1u)
#define RV350_PM4_PKT0_REG(h)        (((h) & 0x1fffu) << 2)
#define RV350_PM4_PKT0_ONE_REG(h)    (((h) >> 15) & 1u)
#define RV350_PM4_PKT1_REG0(h)       (((h) & 0x7ffu) << 2)
#define RV350_PM4_PKT1_REG1(h)       ((((h) >> 11) & 0x7ffu) << 2)
#define RV350_PM4_PKT3_OPCODE(h)     (((h) >> 8) & 0xffu)

#define RV350_PM4_NOP                0x10u
#define RV350_PM4_WAIT_FOR_IDLE      0x26u
#define RV350_PM4_3D_DRAW_VBUF       0x28u
#define RV350_PM4_3D_DRAW_IMMD       0x29u
#define RV350_PM4_3D_DRAW_INDX       0x2au
#define RV350_PM4_3D_LOAD_VBPNTR     0x2fu
#define RV350_PM4_3D_CLEAR_ZMASK     0x32u
#define RV350_PM4_INDX_BUFFER        0x33u
#define RV350_PM4_3D_DRAW_VBUF_2     0x34u
#define RV350_PM4_3D_DRAW_IMMD_2     0x35u
#define RV350_PM4_3D_DRAW_INDX_2     0x36u
#define RV350_PM4_3D_DRAW_128        0x39u

typedef struct RV350CPStream {
    bool ring;
    uint64_t base;
    uint32_t mask;
    uint32_t pos;
    uint32_t end;
} RV350CPStream;

static uint32_t rv350_cp_stream_avail(const RV350State *s,
                                      const RV350CPStream *st)
{
    if (st->ring) {
        return (s->regs.cp_rb_wptr - st->pos) & st->mask;
    }
    return st->end - st->pos;
}

static int rv350_cp_stream_read(RV350State *s, RV350CPStream *st,
                               uint32_t *value)
{
    uint32_t index = st->ring ? (st->pos & st->mask) : st->pos;

    if (rv350_gpu_read(s, st->base + (uint64_t)index * 4u, value,
                       sizeof(*value)) != 0) {
        return -1;
    }
    st->pos = st->ring ? ((st->pos + 1u) & st->mask) : st->pos + 1u;
    s->cp.dwords++;
    return 0;
}

static void rv350_cp_reg_write(RV350State *s, uint32_t reg, uint32_t value)
{
    if (reg >= RV350_MMIO_SIZE) {
        s->cp.faults++;
        qemu_log_mask(LOG_GUEST_ERROR,
                      "rv350-cp: register write outside MMIO: 0x%x\n", reg);
        return;
    }

    /*
     * Packet 0 must not recursively start another CP drain.  A stream that
     * writes CP_RB_WPTR is extremely unusual, but treating it as a plain
     * register write is safer than unbounded recursion.
     */
    rv350_mmio_write(s, reg, value, 4);
}

static bool rv350_cp_is_3d_draw(uint32_t op)
{
    return op == RV350_PM4_3D_DRAW_VBUF ||
           op == RV350_PM4_3D_DRAW_IMMD ||
           op == RV350_PM4_3D_DRAW_INDX ||
           op == RV350_PM4_3D_DRAW_VBUF_2 ||
           op == RV350_PM4_3D_DRAW_IMMD_2 ||
           op == RV350_PM4_3D_DRAW_INDX_2 ||
           op == RV350_PM4_3D_DRAW_128;
}

static int rv350_cp_exec_stream(RV350State *s, RV350CPStream *st,
                                uint32_t budget)
{
    uint32_t start;

    while (rv350_cp_stream_avail(s, st) && budget) {
        uint32_t header;

        start = st->pos;
        if (rv350_cp_stream_read(s, st, &header) != 0) {
            goto fault;
        }

        switch (RV350_PM4_TYPE(header)) {
        case 0: {
            uint32_t count = RV350_PM4_COUNT(header);
            uint32_t i;

            if (count > rv350_cp_stream_avail(s, st)) {
                st->pos = start;
                return 0;
            }
            for (i = 0; i < count; i++) {
                uint32_t value;
                uint32_t reg = RV350_PM4_PKT0_REG(header) +
                               (RV350_PM4_PKT0_ONE_REG(header) ? 0u : i * 4u);

                if (rv350_cp_stream_read(s, st, &value) != 0) {
                    goto fault;
                }
                rv350_cp_reg_write(s, reg, value);
            }
            break;
        }
        case 1: {
            uint32_t value0, value1;

            if (rv350_cp_stream_avail(s, st) < 2) {
                st->pos = start;
                return 0;
            }
            if (rv350_cp_stream_read(s, st, &value0) != 0 ||
                rv350_cp_stream_read(s, st, &value1) != 0) {
                goto fault;
            }
            rv350_cp_reg_write(s, RV350_PM4_PKT1_REG0(header), value0);
            rv350_cp_reg_write(s, RV350_PM4_PKT1_REG1(header), value1);
            break;
        }
        case 2:
            break;
        case 3: {
            uint32_t op = RV350_PM4_PKT3_OPCODE(header);
            uint32_t count = RV350_PM4_COUNT(header);
            uint32_t local[64];
            uint32_t *payload = local;
            uint32_t i;

            if (count > rv350_cp_stream_avail(s, st)) {
                st->pos = start;
                return 0;
            }
            /* The 14-bit count bounds even a full HOSTDATA_BLT to 64 KiB. */
            if (count > ARRAY_SIZE(local)) {
                payload = g_new(uint32_t, count);
            }
            for (i = 0; i < count; i++) {
                if (rv350_cp_stream_read(s, st, &payload[i]) != 0) {
                    if (payload != local) {
                        g_free(payload);
                    }
                    goto fault;
                }
            }

            if (op == RV350_PM4_NOP || op == RV350_PM4_WAIT_FOR_IDLE) {
                /* no device state change */
            } else if (op == RV350_PM4_3D_LOAD_VBPNTR ||
                       rv350_cp_is_3d_draw(op) ||
                       op == RV350_PM4_INDX_BUFFER) {
                rv350_3d_packet3(s, op, payload, count);
            } else if (op == 0x19 || op == 0x1e || op == 0x9a || op == 0x9b ||
                       op == 0x9c || op == 0x94) {
                rv350_2d_cp_packet(s, op, payload, count);
            } else {
                s->cp.unknown_packets++;
                qemu_log_mask(LOG_GUEST_ERROR,
                              "rv350-cp: unsupported packet3 opcode 0x%02x "
                              "(%u dwords)\n", op, count);
            }

            if (payload != local) {
                g_free(payload);
            }
            break;
        }
        }

        s->cp.packets++;
        budget--;
        if (st->ring) {
            s->regs.cp_rb_rptr = st->pos;
        }
    }
    return 0;

fault:
    s->cp.faults++;
    qemu_log_mask(LOG_GUEST_ERROR,
                  "rv350-cp: fetch fault at %s dword %u\n",
                  st->ring ? "ring" : "ib", st->pos);
    /* Never resume decoding in the middle of a packet after a DMA fault. */
    st->pos = start;
    return -1;
}

static void rv350_cp_write_rptr(RV350State *s)
{
    uint32_t addr = s->regs.cp_rb_rptr_addr & ~3u;

    if (!addr || (s->regs.cp_rb_cntl & RV350_CP_RB_NO_UPDATE)) {
        return;
    }
    if (rv350_writeback(s, addr, s->regs.cp_rb_rptr) != 0) {
        s->cp.faults++;
        qemu_log_mask(LOG_GUEST_ERROR,
                      "rv350-cp: RPTR writeback failed at 0x%x\n", addr);
    }
}

void rv350_cp_reset(RV350State *s)
{
    memset(&s->cp, 0, sizeof(s->cp));
}

void rv350_cp_wptr_write(RV350State *s)
{
    RV350CPStream st;
    uint32_t bufsz, ring_dwords, mask;
    int ret;

    if (s->cp.executing) {
        return;
    }
    if (!s->regs.cp_rb_base) {
        return;
    }

    /*
     * CP_CSQ_CNTL selects the command-stream queue (PIO/DMA) mode.  The
     * primary ring buffer is a separate mechanism and remains usable when
     * CSQ mode is zero.
     */

    bufsz = s->regs.cp_rb_cntl & RV350_CP_RB_BUFSZ_MASK;
    if (bufsz > 22) {
        s->cp.faults++;
        qemu_log_mask(LOG_GUEST_ERROR,
                      "rv350-cp: invalid CP_RB_CNTL bufsz %u\n", bufsz);
        return;
    }
    ring_dwords = 2u << bufsz;
    mask = ring_dwords - 1u;

    st = (RV350CPStream) {
        .ring = true,
        .base = s->regs.cp_rb_base,
        .mask = mask,
        .pos = s->regs.cp_rb_rptr & mask,
        .end = 0,
    };

    s->cp.busy = true;
    s->cp.executing = true;
    ret = rv350_cp_exec_stream(s, &st, 2u * ring_dwords);
    s->cp.executing = false;
    s->cp.busy = false;

    s->regs.cp_rb_rptr = st.pos;
    rv350_cp_write_rptr(s);

    if (ret < 0) {
        qemu_log_mask(LOG_GUEST_ERROR, "rv350-cp: ring drain failed\n");
    }
    rv350_signal_gui_idle(s);
}

void rv350_cp_ib_write(RV350State *s)
{
    RV350CPStream st;
    uint32_t base = s->regs.cp_ib_base;
    uint32_t ndw = s->regs.cp_ib_bufsz;
    bool was_executing = s->cp.executing;
    bool was_busy = s->cp.busy;
    int ret;

    if (s->cp.in_ib || !base || !ndw) {
        return;
    }
    if (ndw > RV350_CP_IB_MAX_DWORDS) {
        s->cp.faults++;
        qemu_log_mask(LOG_GUEST_ERROR,
                      "rv350-cp: invalid CP_IB_BUFSZ %u\n", ndw);
        return;
    }

    st = (RV350CPStream) {
        .ring = false,
        .base = base & ~3u,
        .mask = 0,
        .pos = 0,
        .end = ndw,
    };

    if (s->debug) {
        qemu_log_mask(LOG_UNIMP, "rv350-cp-ib: base=%08x ndw=%u\n", base, ndw);
    }
    s->cp.indirect_buffers++;
    s->cp.busy = true;
    s->cp.executing = true;
    s->cp.in_ib = true;
    ret = rv350_cp_exec_stream(s, &st, ndw);
    s->cp.in_ib = false;
    s->cp.executing = was_executing;
    s->cp.busy = was_busy;

    if (ret < 0) {
        qemu_log_mask(LOG_GUEST_ERROR, "rv350-cp: indirect buffer failed\n");
    }

    /*
     * CP_IB_BUFSZ is a remaining-dword counter, not a sticky size.  The
     * driver polls it after submitting an IB and declares the GPU stuck if it
     * never returns to zero.
     */
    s->regs.cp_ib_bufsz = 0;
    rv350_signal_gui_idle(s);
}
