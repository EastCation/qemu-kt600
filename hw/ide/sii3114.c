/*
 * QEMU SiI3114 PCI to 4-port Serial ATA controller emulation.
 *
 * This is a local fork addition for the MoeRain C-KT600L (VIA KT600 +
 * VT8237) machine, not intended for upstream submission.
 *
 * The SiI3114 is the 4-port sibling of the SiI3112A.  It keeps the same
 * BMDMA + taskfile + SATA control register layout, extends the MMIO BAR
 * to 0x400 bytes and adds two more channels at 0x200/0x280.  The register
 * offsets below match the Linux sata_sil driver's sil_port[] table:
 *
 *      tf     ctl   bmdma  bmdma2 fifo   scr    sien   mode   sfis
 * p0   0x080  0x08a 0x000  0x010  0x040  0x100  0x148  0x0b4  0x14c
 * p1   0x0c0  0x0ca 0x008  0x018  0x044  0x180  0x1c8  0x0f4  0x1cc
 * p2   0x280  0x28a 0x200  0x210  0x240  0x300  0x348  0x2b4  0x34c
 * p3   0x2c0  0x2ca 0x208  0x218  0x244  0x380  0x3c8  0x2f4  0x3cc
 *
 * The option ROM that provides Int13 boot support is proprietary and is
 * not shipped with QEMU.  Supply it with `-device sii3114,romfile=...`
 * (the same model used by the Voodoo3 device).
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "hw/ide/pci.h"
#include "hw/pci/pci.h"
#include "qemu/module.h"
#include "qom/object.h"
#include "ide-internal.h"

#define TYPE_SII3114_PCI "sii3114"
OBJECT_DECLARE_SIMPLE_TYPE(SiI3114PCIState, SII3114_PCI)

#define SII3114_NUM_PORTS 4
#define SII3114_MMIO_SIZE 0x400

/* SYSCFG (0x48): interrupt mask bits for channels 0..3 */
#define SII3114_MASK_IDE0_INT (1u << 22)

typedef struct SiI3114Port {
    uint16_t tf;        /* taskfile base (8 bytes) */
    uint16_t ctl;       /* control/altstatus */
    uint16_t bmdma;     /* BMDMA base (8 bytes) */
    uint16_t bmdma2;    /* combined BMDMA/SATA status */
    uint16_t fifo;      /* FIFO arbitration config (16-bit) */
    uint16_t scr;       /* SControl (4 bytes), SStatus, SError */
    uint16_t sien;      /* SATA interrupt enable (32-bit) */
    uint16_t xfer_mode; /* transfer mode (32-bit) */
    uint16_t sfis;      /* SATA FIS config (32-bit) */
    uint16_t confstat;  /* channel configuration/status (32-bit) */
} SiI3114Port;

static const SiI3114Port sii3114_ports[SII3114_NUM_PORTS] = {
    { 0x080, 0x08a, 0x000, 0x010, 0x040, 0x100, 0x148, 0x0b4, 0x14c, 0x0a0 },
    { 0x0c0, 0x0ca, 0x008, 0x018, 0x044, 0x180, 0x1c8, 0x0f4, 0x1cc, 0x0e0 },
    { 0x280, 0x28a, 0x200, 0x210, 0x240, 0x300, 0x348, 0x2b4, 0x34c, 0x2a0 },
    { 0x2c0, 0x2ca, 0x208, 0x218, 0x244, 0x380, 0x3c8, 0x2f4, 0x3cc, 0x2e0 },
};

typedef struct SiI3114PortRegs {
    uint32_t confstat;      /* bit 11 = SATA/IDE interrupt pending */
    uint32_t scontrol;
    uint32_t serror;
    uint32_t sien;
    uint32_t xfer_mode;
    uint32_t sfis;
    uint16_t fifo;
    uint8_t swdata;
    uint8_t bm_cmd;         /* raw BMDMA command byte (keeps INTR_STEERING) */
} SiI3114PortRegs;

struct SiI3114PCIState {
    PCIIDEState parent_obj;

    MemoryRegion mmio;
    SiI3114PortRegs regs[SII3114_NUM_PORTS];
    uint32_t syscfg;

    /* PCI config indirect index port (0xc0); data lives at 0xc4 */
    uint32_t indirect_index;

    /* BIOS "combined" legacy mode: the option ROM presents the four SATA
     * ports as two ATA channels with two devices each.  Port 2 is the
     * slave of channel 0 (taskfile 0x80) and port 3 is the slave of
     * channel 1 (taskfile 0xc0); the device/head DRV bit selects them.
     * Linux (native mode) instead addresses ports 2/3 through the
     * separate taskfiles at 0x280/0x2c0.  legacy_unit[] latches the
     * current DRV selection for each channel's legacy taskfile. */
    uint8_t legacy_unit[2];

    /* PCIIDEState only has bus[2]/bmdma[2]; the 3114 needs two more. */
    IDEBus bus_extra[2];
    BMDMAState bmdma_extra[2];
};

static IDEBus *sii3114_bus(SiI3114PCIState *s, int port)
{
    if (port < 2) {
        return &s->parent_obj.bus[port];
    }
    return &s->bus_extra[port - 2];
}

static BMDMAState *sii3114_bmdma(SiI3114PCIState *s, int port)
{
    if (port < 2) {
        return &s->parent_obj.bmdma[port];
    }
    return &s->bmdma_extra[port - 2];
}

/* Map a legacy IDE channel (0/1) to the physical SATA port currently
 * selected by that channel's device/head DRV bit. */
static int sii3114_legacy_port(SiI3114PCIState *s, int ch)
{
    return s->legacy_unit[ch] ? ch + 2 : ch;
}

static bool sii3114_port_has_drive(SiI3114PCIState *s, int port)
{
    IDEBus *bus = sii3114_bus(s, port);

    return bus->ifs[0].blk != NULL || bus->ifs[1].blk != NULL;
}

/* Helpers for sub-dword register access.  off is the byte offset inside
 * the register, size is the access size. */
static uint64_t sii3114_reg_read(uint32_t value, hwaddr off, unsigned size)
{
    uint64_t ret = 0;
    unsigned i;

    for (i = 0; i < size; i++) {
        unsigned shift = 8 * (off + i);
        if (shift >= 32) {
            break;
        }
        ret |= (uint64_t)((value >> shift) & 0xff) << (8 * i);
    }
    return ret;
}

static void sii3114_reg_write(uint32_t *reg, hwaddr off, uint64_t val,
                              unsigned size)
{
    unsigned i;

    for (i = 0; i < size; i++) {
        unsigned shift = 8 * (off + i);
        if (shift >= 32) {
            break;
        }
        *reg = (*reg & ~(0xffu << shift)) |
               (((val >> (8 * i)) & 0xff) << shift);
    }
}

static uint16_t sii3114_reg16_read(uint16_t value, hwaddr off, unsigned size)
{
    uint16_t ret = 0;
    unsigned i;

    for (i = 0; i < size; i++) {
        unsigned shift = 8 * (off + i);
        if (shift >= 16) {
            break;
        }
        ret |= (uint16_t)((value >> shift) & 0xff) << (8 * i);
    }
    return ret;
}

static void sii3114_reg16_write(uint16_t *reg, hwaddr off, uint64_t val,
                                unsigned size)
{
    unsigned i;

    for (i = 0; i < size; i++) {
        unsigned shift = 8 * (off + i);
        if (shift >= 16) {
            break;
        }
        *reg = (*reg & ~(0xffu << shift)) |
               (((val >> (8 * i)) & 0xff) << shift);
    }
}

static uint64_t sii3114_bmdma_read(SiI3114PCIState *s, int port,
                                   hwaddr off, unsigned size)
{
    BMDMAState *bm = sii3114_bmdma(s, port);
    uint64_t val = 0;
    unsigned i;

    for (i = 0; i < size; i++) {
        uint8_t byte;
        hwaddr r = off + i;

        switch (r) {
        case 0:
            byte = s->regs[port].bm_cmd;
            break;
        case 1:
            byte = s->regs[port].swdata;
            break;
        case 2:
            byte = bm->status;
            break;
        case 3:
            byte = 0;
            break;
        case 4 ... 7:
            byte = bmdma_addr_ioport_ops.read(bm, r - 4, 1);
            break;
        default:
            byte = 0xff;
            break;
        }
        val |= (uint64_t)byte << (8 * i);
    }
    return val;
}

static void sii3114_bmdma_write(SiI3114PCIState *s, int port,
                                hwaddr off, uint64_t val, unsigned size)
{
    BMDMAState *bm = sii3114_bmdma(s, port);
    unsigned i;

    for (i = 0; i < size; i++) {
        uint8_t byte = (val >> (8 * i)) & 0xff;
        hwaddr r = off + i;

        switch (r) {
        case 0:
            s->regs[port].bm_cmd = byte;
            bmdma_cmd_writeb(bm, byte);
            break;
        case 1:
            s->regs[port].swdata = byte & 0x3f;
            break;
        case 2:
            bmdma_status_writeb(bm, byte);
            break;
        case 3:
            break;
        case 4 ... 7:
            bmdma_addr_ioport_ops.write(bm, r - 4, byte, 1);
            break;
        default:
            break;
        }
    }
}

/* The BMDMA2 register combines the raw command byte, the per-channel
 * SATA interrupt bits and the BMDMA status of this and the next channel.
 * This mirrors what sii3112.c does for its two channels. */
static uint32_t sii3114_bmdma2_value(SiI3114PCIState *s, int port)
{
    BMDMAState *bm = sii3114_bmdma(s, port);
    uint32_t v = s->regs[port].bm_cmd;

    if (s->regs[port].confstat & (1u << 11)) {
        v |= 1u << 4;   /* SATAINT for this channel */
    }
    v |= (uint32_t)bm->status << 16;

    if ((port & 1) == 0) {
        BMDMAState *bm_next = sii3114_bmdma(s, port + 1);

        if (s->regs[port + 1].confstat & (1u << 11)) {
            v |= 1u << 6;   /* SATAINT for the next channel */
        }
        if (bm_next->status & BM_STATUS_INT) {
            v |= 1u << 14;
        }
        v |= (uint32_t)bm_next->status << 24;
    }
    return v;
}

static void sii3114_update_irq(SiI3114PCIState *s)
{
    int i, set = 0;

    for (i = 0; i < SII3114_NUM_PORTS; i++) {
        if (s->syscfg & (SII3114_MASK_IDE0_INT << i)) {
            continue;
        }
        set |= s->regs[i].confstat & (1u << 11);
    }
    pci_set_irq(PCI_DEVICE(s), set ? 1 : 0);
}

static void sii3114_set_irq(void *opaque, int n, int level)
{
    SiI3114PCIState *s = opaque;

    if (level) {
        s->regs[n].confstat |= 1u << 11;
    } else {
        s->regs[n].confstat &= ~(1u << 11);
    }
    sii3114_update_irq(s);
}

static uint64_t sii3114_reg_read_fn(void *opaque, hwaddr addr, unsigned size)
{
    SiI3114PCIState *s = opaque;
    IDEBus *bus;
    int i;

    /* Global system configuration / interrupt mask */
    if (addr >= 0x48 && addr < 0x4c) {
        return sii3114_reg_read(s->syscfg, addr - 0x48, size);
    }

    for (i = 0; i < SII3114_NUM_PORTS; i++) {
        const SiI3114Port *p = &sii3114_ports[i];
        int port = (i < 2) ? sii3114_legacy_port(s, i) : i;

        if (addr >= p->tf && addr < p->tf + 8) {
            hwaddr off = addr - p->tf;
            uint64_t v;

            bus = sii3114_bus(s, port);
            v = pci_ide_data_le_ops.read(bus, off, size);
            /* Reflect the selected drive in the device/head DRV bit. */
            if (i < 2 && off <= 6 && off + size > 6) {
                unsigned shift = 8 * (6 - off);

                v |= (uint64_t)s->legacy_unit[i] << (shift + 4);
            }
            return v;
        }
        if (addr == p->ctl) {
            bus = sii3114_bus(s, port);
            return pci_ide_cmd_le_ops.read(bus, 2, size);
        }
        if (addr >= p->bmdma && addr < p->bmdma + 8) {
            return sii3114_bmdma_read(s, port, addr - p->bmdma, size);
        }
        if (addr >= p->bmdma2 && addr < p->bmdma2 + 4) {
            uint32_t v = sii3114_bmdma2_value(s, i);
            return sii3114_reg_read(v, addr - p->bmdma2, size);
        }
        if (addr >= p->fifo && addr < p->fifo + 2) {
            return sii3114_reg16_read(s->regs[i].fifo, addr - p->fifo, size);
        }
        if (addr >= p->scr && addr < p->scr + 4) {
            return sii3114_reg_read(s->regs[i].scontrol, addr - p->scr, size);
        }
        if (addr >= p->scr + 4 && addr < p->scr + 8) {
            uint32_t v = sii3114_port_has_drive(s, i) ? 0x113 : 0;
            return sii3114_reg_read(v, addr - (p->scr + 4), size);
        }
        if (addr >= p->scr + 8 && addr < p->scr + 12) {
            return sii3114_reg_read(s->regs[i].serror,
                                    addr - (p->scr + 8), size);
        }
        if (addr >= p->sien && addr < p->sien + 4) {
            return sii3114_reg_read(s->regs[i].sien, addr - p->sien, size);
        }
        if (addr >= p->xfer_mode && addr < p->xfer_mode + 4) {
            return sii3114_reg_read(s->regs[i].xfer_mode,
                                    addr - p->xfer_mode, size);
        }
        if (addr >= p->sfis && addr < p->sfis + 4) {
            return sii3114_reg_read(s->regs[i].sfis, addr - p->sfis, size);
        }
        if (addr >= p->confstat && addr < p->confstat + 4) {
            return sii3114_reg_read(s->regs[i].confstat,
                                    addr - p->confstat, size);
        }
    }
    return 0;
}

static void sii3114_reg_write_fn(void *opaque, hwaddr addr, uint64_t val,
                                 unsigned size)
{
    SiI3114PCIState *s = opaque;
    IDEBus *bus;
    int i;

    if (addr >= 0x48 && addr < 0x4c) {
        sii3114_reg_write(&s->syscfg, addr - 0x48, val, size);
        sii3114_update_irq(s);
        return;
    }

    for (i = 0; i < SII3114_NUM_PORTS; i++) {
        const SiI3114Port *p = &sii3114_ports[i];
        int port = (i < 2) ? sii3114_legacy_port(s, i) : i;

        if (addr >= p->tf && addr < p->tf + 8) {
            hwaddr off = addr - p->tf;
            uint64_t v = val;

            /* Latch the DRV selection from writes to device/head, then
             * present the chosen port as that bus's single (master)
             * device, since each native bus has only one drive. */
            if (i < 2 && off <= 6 && off + size > 6) {
                unsigned shift = 8 * (6 - off);
                uint8_t dh = (val >> shift) & 0xff;

                s->legacy_unit[i] = (dh >> 4) & 1;
                v &= ~(0x10ULL << shift);
                port = sii3114_legacy_port(s, i);
            }
            bus = sii3114_bus(s, port);
            pci_ide_data_le_ops.write(bus, off, v, size);
            return;
        }
        if (addr == p->ctl) {
            bus = sii3114_bus(s, port);
            pci_ide_cmd_le_ops.write(bus, 2, val, size);
            return;
        }
        if (addr >= p->bmdma && addr < p->bmdma + 8) {
            sii3114_bmdma_write(s, port, addr - p->bmdma, val, size);
            return;
        }
        if (addr >= p->bmdma2 && addr < p->bmdma2 + 4) {
            /* BMDMA2: the low byte is a second copy of the BMDMA command
             * register, and this is where the SiI Linux driver actually
             * starts DMA (it uses BMDMA2 so large block transfers work).
             * Bytes 1/2 alias SWDATA and the BMDMA status. */
            BMDMAState *bm = sii3114_bmdma(s, i);
            hwaddr off = addr - p->bmdma2;
            unsigned k;

            for (k = 0; k < size; k++) {
                uint8_t byte = (val >> (8 * k)) & 0xff;

                switch (off + k) {
                case 0:
                    s->regs[i].bm_cmd = byte;
                    bmdma_cmd_writeb(bm, byte);
                    break;
                case 1:
                    s->regs[i].swdata = byte & 0x3f;
                    break;
                case 2:
                    bmdma_status_writeb(bm, byte);
                    break;
                default:
                    break;
                }
            }
            return;
        }
        if (addr >= p->fifo && addr < p->fifo + 2) {
            sii3114_reg16_write(&s->regs[i].fifo, addr - p->fifo, val, size);
            return;
        }
        if (addr >= p->scr && addr < p->scr + 4) {
            uint32_t old = s->regs[i].scontrol;

            sii3114_reg_write(&s->regs[i].scontrol, addr - p->scr, val, size);
            if (!(old & 1) && (s->regs[i].scontrol & 1)) {
                ide_bus_reset(sii3114_bus(s, i), IDE_RESET_HARDWARE);
            }
            return;
        }
        if (addr >= p->scr + 4 && addr < p->scr + 8) {
            /* SStatus is read-only. */
            return;
        }
        if (addr >= p->scr + 8 && addr < p->scr + 12) {
            /* SError: write-one-to-clear. */
            uint32_t v = val;
            unsigned bit;

            for (bit = 8 * (addr - (p->scr + 8));
                 bit < 8 * (addr - (p->scr + 8)) + 8 * size && bit < 32;
                 bit++) {
                if ((v >> (bit - 8 * (addr - (p->scr + 8)))) & 1) {
                    s->regs[i].serror &= ~(1u << bit);
                }
            }
            return;
        }
        if (addr >= p->sien && addr < p->sien + 4) {
            sii3114_reg_write(&s->regs[i].sien, addr - p->sien, val, size);
            return;
        }
        if (addr >= p->xfer_mode && addr < p->xfer_mode + 4) {
            sii3114_reg_write(&s->regs[i].xfer_mode,
                              addr - p->xfer_mode, val, size);
            return;
        }
        if (addr >= p->sfis && addr < p->sfis + 4) {
            sii3114_reg_write(&s->regs[i].sfis, addr - p->sfis, val, size);
            return;
        }
        if (addr >= p->confstat && addr < p->confstat + 4) {
            sii3114_reg_write(&s->regs[i].confstat,
                              addr - p->confstat, val, size);
            return;
        }
    }
}

static const MemoryRegionOps sii3114_reg_ops = {
    .read = sii3114_reg_read_fn,
    .write = sii3114_reg_write_fn,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void sii3114_reset(DeviceState *dev)
{
    SiI3114PCIState *s = SII3114_PCI(dev);
    int i;

    for (i = 0; i < SII3114_NUM_PORTS; i++) {
        s->regs[i].confstat = 0x6515u << 16;
        s->regs[i].scontrol = 0;
        s->regs[i].serror = 0;
        s->regs[i].sien = 0;
        s->regs[i].xfer_mode = 0;
        s->regs[i].sfis = 0;
        s->regs[i].fifo = 0;
        s->regs[i].swdata = 0;
        s->regs[i].bm_cmd = 0;
        ide_bus_reset(sii3114_bus(s, i), IDE_RESET_HARDWARE);
    }
    s->syscfg = 0;
    s->indirect_index = 0;
    s->legacy_unit[0] = 0;
    s->legacy_unit[1] = 0;
    sii3114_update_irq(s);
}

/*
 * SiI3114 serial EEPROM (SROM) interface lives in PCI config space at
 * 0x98..0x9f.  The on-board option ROM writes an address/command there
 * and then polls the BUSY bit (bit 1) of the status byte at 0x9b.  A
 * plain QEMU config space stores the written byte verbatim, so the BUSY
 * bit would never clear and the ROM would spin forever.  Model an idle,
 * error-free SROM instead: reads report ready and writes are absorbed.
 */
#define SII3114_SROM_FIRST 0x98
#define SII3114_SROM_LAST  0xa0

static uint32_t sii3114_config_read(PCIDevice *d, uint32_t addr, int len)
{
    SiI3114PCIState *s = SII3114_PCI(d);

    if (addr >= SII3114_SROM_FIRST && addr + len <= SII3114_SROM_LAST) {
        return 0;
    }
    /* 0xc0/0xc4 are the indirect index/data window into the internal
     * register space (BAR5).  The option ROM uses these to probe SStatus
     * and the other per-channel registers before BAR5 is usable. */
    if (addr >= 0xc0 && addr + len <= 0xc4) {
        return sii3114_reg_read(s->indirect_index, addr - 0xc0, len);
    }
    if (addr >= 0xc4 && addr + len <= 0xc8) {
        return (uint32_t)sii3114_reg_read_fn(s,
                   s->indirect_index + (addr - 0xc4), len);
    }
    return pci_default_read_config(d, addr, len);
}

static void sii3114_config_write(PCIDevice *d, uint32_t addr, uint32_t val,
                                 int len)
{
    SiI3114PCIState *s = SII3114_PCI(d);

    if (addr >= SII3114_SROM_FIRST && addr + len <= SII3114_SROM_LAST) {
        return;
    }
    if (addr >= 0xc0 && addr + len <= 0xc4) {
        sii3114_reg_write(&s->indirect_index, addr - 0xc0, val, len);
        return;
    }
    if (addr >= 0xc4 && addr + len <= 0xc8) {
        sii3114_reg_write_fn(s, s->indirect_index + (addr - 0xc4), val, len);
        return;
    }
    pci_default_write_config(d, addr, val, len);
}

static void sii3114_pci_realize(PCIDevice *dev, Error **errp)
{
    SiI3114PCIState *s = SII3114_PCI(dev);
    DeviceState *ds = DEVICE(dev);
    MemoryRegion *mr;
    int i;

    pci_config_set_interrupt_pin(dev->config, 1);
    pci_set_byte(dev->config + PCI_CACHE_LINE_SIZE, 8);
    pci_set_word(dev->config + PCI_SUBSYSTEM_VENDOR_ID, 0x1095);
    pci_set_word(dev->config + PCI_SUBSYSTEM_ID, 0x3114);

    /* BAR5: 0x400 bytes of MMIO covering all four channels */
    memory_region_init_io(&s->mmio, OBJECT(s), &sii3114_reg_ops, s,
                          "sii3114.bar5", SII3114_MMIO_SIZE);
    pci_register_bar(dev, 5, PCI_BASE_ADDRESS_SPACE_MEMORY, &s->mmio);

    /* BAR0-BAR4 are PCI I/O aliases into BAR5, covering channels 0/1
     * and the shared BMDMA registers, exactly like the SiI3112. */
    mr = g_new(MemoryRegion, 1);
    memory_region_init_alias(mr, OBJECT(s), "sii3114.bar0", &s->mmio, 0x80, 8);
    pci_register_bar(dev, 0, PCI_BASE_ADDRESS_SPACE_IO, mr);

    mr = g_new(MemoryRegion, 1);
    memory_region_init_alias(mr, OBJECT(s), "sii3114.bar1", &s->mmio, 0x88, 4);
    pci_register_bar(dev, 1, PCI_BASE_ADDRESS_SPACE_IO, mr);

    mr = g_new(MemoryRegion, 1);
    memory_region_init_alias(mr, OBJECT(s), "sii3114.bar2", &s->mmio, 0xc0, 8);
    pci_register_bar(dev, 2, PCI_BASE_ADDRESS_SPACE_IO, mr);

    mr = g_new(MemoryRegion, 1);
    memory_region_init_alias(mr, OBJECT(s), "sii3114.bar3", &s->mmio, 0xc8, 4);
    pci_register_bar(dev, 3, PCI_BASE_ADDRESS_SPACE_IO, mr);

    mr = g_new(MemoryRegion, 1);
    memory_region_init_alias(mr, OBJECT(s), "sii3114.bar4", &s->mmio, 0x00, 16);
    pci_register_bar(dev, 4, PCI_BASE_ADDRESS_SPACE_IO, mr);

    qdev_init_gpio_in(ds, sii3114_set_irq, SII3114_NUM_PORTS);

    for (i = 0; i < SII3114_NUM_PORTS; i++) {
        IDEBus *bus = sii3114_bus(s, i);
        BMDMAState *bm = sii3114_bmdma(s, i);

        ide_bus_init(bus, sizeof(*bus), ds, i, 1);
        bus->is_sata = true;
        ide_bus_init_output_irq(bus, qdev_get_gpio_in(ds, i));
        bmdma_init(bus, bm, &s->parent_obj);
        ide_bus_register_restart_cb(bus);
    }
}

static void sii3114_pci_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    PCIDeviceClass *pd = PCI_DEVICE_CLASS(klass);

    pd->vendor_id = 0x1095;
    pd->device_id = 0x3114;
    pd->class_id = PCI_CLASS_STORAGE_RAID;
    pd->revision = 0x02;
    pd->realize = sii3114_pci_realize;
    pd->config_read = sii3114_config_read;
    pd->config_write = sii3114_config_write;
    device_class_set_legacy_reset(dc, sii3114_reset);
    dc->desc = "SiI3114 SATA/RAID controller";
    set_bit(DEVICE_CATEGORY_STORAGE, dc->categories);
    /* The Silicon Image option ROM is proprietary; the user supplies it
     * with -device sii3114,romfile=<b5500.bin>. */
    pd->romfile = NULL;
}

static const TypeInfo sii3114_pci_info = {
    .name = TYPE_SII3114_PCI,
    .parent = TYPE_PCI_IDE,
    .instance_size = sizeof(SiI3114PCIState),
    .class_init = sii3114_pci_class_init,
};

static void sii3114_register_types(void)
{
    type_register_static(&sii3114_pci_info);
}

type_init(sii3114_register_types)
