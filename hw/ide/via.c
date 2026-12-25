/*
 * QEMU IDE Emulation: PCI VIA82C686B support.
 *
 * Copyright (c) 2003 Fabrice Bellard
 * Copyright (c) 2006 Openedhand Ltd.
 * Copyright (c) 2010 Huacai Chen <zltjiangshi@gmail.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "qemu/osdep.h"
#include "hw/pci/pci.h"
#include "migration/vmstate.h"
#include "qemu/module.h"
#include "qemu/range.h"
#include "system/dma.h"
#include "hw/isa/vt82c686.h"
#include "hw/ide/pci.h"
#include "hw/core/irq.h"
#include "ide-internal.h"
#include "trace.h"

static uint64_t bmdma_read(void *opaque, hwaddr addr,
                           unsigned size)
{
    BMDMAState *bm = opaque;
    uint32_t val;

    if (size != 1) {
        return ((uint64_t)1 << (size * 8)) - 1;
    }

    switch (addr & 3) {
    case 0:
        val = bm->cmd;
        break;
    case 2:
        val = bm->status;
        break;
    default:
        val = 0xff;
        break;
    }

    trace_bmdma_read_via(addr, val);
    return val;
}

static void bmdma_write(void *opaque, hwaddr addr,
                        uint64_t val, unsigned size)
{
    BMDMAState *bm = opaque;

    if (size != 1) {
        return;
    }

    trace_bmdma_write_via(addr, val);
    switch (addr & 3) {
    case 0:
        bmdma_cmd_writeb(bm, val);
        break;
    case 2:
        bmdma_status_writeb(bm, val);
        break;
    default:;
    }
}

static const MemoryRegionOps via_bmdma_ops = {
    .read = bmdma_read,
    .write = bmdma_write,
};

static void bmdma_setup_bar(PCIIDEState *d)
{
    int i;

    memory_region_init(&d->bmdma_bar, OBJECT(d), "via-bmdma-container", 16);
    for (i = 0; i < ARRAY_SIZE(d->bmdma); i++) {
        BMDMAState *bm = &d->bmdma[i];

        memory_region_init_io(&bm->extra_io, OBJECT(d), &via_bmdma_ops, bm,
                              "via-bmdma", 4);
        memory_region_add_subregion(&d->bmdma_bar, i * 8, &bm->extra_io);
        memory_region_init_io(&bm->addr_ioport, OBJECT(d),
                              &bmdma_addr_ioport_ops, bm, "bmdma", 4);
        memory_region_add_subregion(&d->bmdma_bar, i * 8 + 4, &bm->addr_ioport);
    }
}

static void via_ide_set_irq(void *opaque, int n, int level)
{
    PCIIDEState *s = opaque;
    PCIDevice *d = PCI_DEVICE(s);

    if (level) {
        d->config[0x70 + n * 8] |= 0x80;
    } else {
        d->config[0x70 + n * 8] &= ~0x80;
    }

    qemu_set_irq(s->isa_irq[n], level);
}

static void via_ide_reset(DeviceState *dev)
{
    PCIIDEState *d = PCI_IDE(dev);
    PCIDevice *pd = PCI_DEVICE(dev);
    uint8_t *pci_conf = pd->config;
    int i;

    for (i = 0; i < ARRAY_SIZE(d->bus); i++) {
        ide_bus_reset(&d->bus[i], IDE_RESET_HARDWARE);
    }

    pci_config_set_prog_interface(pci_conf, 0x8a); /* legacy mode */
    pci_ide_update_mode(d);

    pci_set_word(pci_conf + PCI_COMMAND, PCI_COMMAND_IO | PCI_COMMAND_WAIT);
    pci_set_word(pci_conf + PCI_STATUS, PCI_STATUS_FAST_BACK |
                 PCI_STATUS_DEVSEL_MEDIUM);

    pci_set_byte(pci_conf + PCI_INTERRUPT_LINE, 0xe);

    /* IDE chip enable, IDE configuration 1/2, IDE FIFO Configuration*/
    pci_set_long(pci_conf + 0x40, 0x0a090600);
    /* IDE misc configuration 1/2/3 */
    pci_set_long(pci_conf + 0x44, 0x00c00068);
    /* IDE Timing control */
    pci_set_long(pci_conf + 0x48, 0xa8a8a8a8);
    /* IDE Address Setup Time */
    pci_set_long(pci_conf + 0x4c, 0x000000ff);
    /* UltraDMA Extended Timing Control*/
    pci_set_long(pci_conf + 0x50, 0x07070707);
    /* UltraDMA FIFO Control */
    pci_set_long(pci_conf + 0x54, 0x00000004);
    /* IDE primary sector size */
    pci_set_long(pci_conf + 0x60, 0x00000200);
    /* IDE secondary sector size */
    pci_set_long(pci_conf + 0x68, 0x00000200);
    /* PCI PM Block */
    pci_set_long(pci_conf + 0xc0, 0x00020001);
}

static uint32_t via_ide_cfg_read(PCIDevice *pd, uint32_t addr, int len)
{
    uint32_t val = pci_default_read_config(pd, addr, len);
    uint8_t mode = pd->config[PCI_CLASS_PROG];

    if ((mode & 0xf) == 0xa) {
        if (ranges_overlap(addr, len, PCI_BASE_ADDRESS_0, 16)) {
            /* BARs 0-3 always read back zero in legacy mode */
            for (int i = addr; i < addr + len; i++) {
                if (i >= PCI_BASE_ADDRESS_0 && i < PCI_BASE_ADDRESS_0 + 16) {
                    val &= ~(0xffULL << ((i - addr) << 3));
                }
            }
        }
        if (addr == PCI_BASE_ADDRESS_4 && val == PCI_BASE_ADDRESS_SPACE_IO) {
            /* BAR4 default value if unset */
            val = 0xcc00 | PCI_BASE_ADDRESS_SPACE_IO;
        }
    }

    return val;
}

static void via_ide_cfg_write(PCIDevice *pd, uint32_t addr,
                              uint32_t val, int len)
{
    PCIIDEState *d = PCI_IDE(pd);

    pci_default_write_config(pd, addr, val, len);

    if (range_covers_byte(addr, len, PCI_CLASS_PROG)) {
        pci_ide_update_mode(d);
    }
}

static void via_ide_realize(PCIDevice *dev, Error **errp)
{
    PCIIDEState *d = PCI_IDE(dev);
    DeviceState *ds = DEVICE(dev);
    uint8_t *pci_conf = dev->config;
    int i;

    pci_set_long(pci_conf + PCI_CAPABILITY_LIST, 0x000000c0);
    dev->wmask[PCI_INTERRUPT_LINE] = 0;
    dev->wmask[PCI_CLASS_PROG] = 5;

    memory_region_init_io(&d->data_bar[0], OBJECT(d), &pci_ide_data_le_ops,
                          &d->bus[0], "via-ide0-data", 8);
    pci_register_bar(dev, 0, PCI_BASE_ADDRESS_SPACE_IO, &d->data_bar[0]);

    memory_region_init_io(&d->cmd_bar[0], OBJECT(d), &pci_ide_cmd_le_ops,
                          &d->bus[0], "via-ide0-cmd", 4);
    pci_register_bar(dev, 1, PCI_BASE_ADDRESS_SPACE_IO, &d->cmd_bar[0]);

    memory_region_init_io(&d->data_bar[1], OBJECT(d), &pci_ide_data_le_ops,
                          &d->bus[1], "via-ide1-data", 8);
    pci_register_bar(dev, 2, PCI_BASE_ADDRESS_SPACE_IO, &d->data_bar[1]);

    memory_region_init_io(&d->cmd_bar[1], OBJECT(d), &pci_ide_cmd_le_ops,
                          &d->bus[1], "via-ide1-cmd", 4);
    pci_register_bar(dev, 3, PCI_BASE_ADDRESS_SPACE_IO, &d->cmd_bar[1]);

    bmdma_setup_bar(d);
    pci_register_bar(dev, 4, PCI_BASE_ADDRESS_SPACE_IO, &d->bmdma_bar);

    qdev_init_gpio_in(ds, via_ide_set_irq, ARRAY_SIZE(d->bus));
    for (i = 0; i < ARRAY_SIZE(d->bus); i++) {
        ide_bus_init(&d->bus[i], sizeof(d->bus[i]), ds, i, MAX_IDE_DEVS);
        ide_bus_init_output_irq(&d->bus[i], qdev_get_gpio_in(ds, i));

        bmdma_init(&d->bus[i], &d->bmdma[i], d);
        ide_bus_register_restart_cb(&d->bus[i]);
    }
}

static void via_ide_exitfn(PCIDevice *dev)
{
    PCIIDEState *d = PCI_IDE(dev);
    unsigned i;

    for (i = 0; i < ARRAY_SIZE(d->bmdma); ++i) {
        memory_region_del_subregion(&d->bmdma_bar, &d->bmdma[i].extra_io);
        memory_region_del_subregion(&d->bmdma_bar, &d->bmdma[i].addr_ioport);
    }
}

static void via_ide_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    PCIDeviceClass *k = PCI_DEVICE_CLASS(klass);

    device_class_set_legacy_reset(dc, via_ide_reset);
    dc->vmsd = &vmstate_ide_pci;
    /* Reason: only works as function of VIA southbridge */
    dc->user_creatable = false;

    k->config_read = via_ide_cfg_read;
    k->config_write = via_ide_cfg_write;
    k->realize = via_ide_realize;
    k->exit = via_ide_exitfn;
    k->vendor_id = PCI_VENDOR_ID_VIA;
    k->device_id = PCI_DEVICE_ID_VIA_IDE;
    k->revision = 0x06;
    k->class_id = PCI_CLASS_STORAGE_IDE;
    set_bit(DEVICE_CATEGORY_STORAGE, dc->categories);
}

static const TypeInfo via_ide_info = {
    .name          = TYPE_VIA_IDE,
    .parent        = TYPE_PCI_IDE,
    .class_init    = via_ide_class_init,
};

/*
 * VIA VT6420 SATA controller, the SATA part of the VT8237 south bridge.
 *
 * It is a two-port SATA controller built on the standard PCI IDE/BMDMA
 * register layout, plus a 256-byte I/O BAR (BAR 5) holding the per-port
 * SATA control/status registers.  This is exactly the interface the
 * Linux sata_via driver (vt6420) and the Windows viamraid driver expect.
 */
typedef struct ViaSATAState {
    PCIIDEState parent_obj;
    MemoryRegion scr_bar;
    uint32_t scr_control[2];
    uint8_t irq_level;
} ViaSATAState;

#define VIA_SATA_SCR_PORT_SIZE 128
#define VIA_SATA_SCR_STATUS    0
#define VIA_SATA_SCR_ERROR     1
#define VIA_SATA_SCR_CONTROL   2

static bool via_sata_link_up(ViaSATAState *s, int port)
{
    PCIIDEState *d = &s->parent_obj;

    return d->bus[port].master != NULL || d->bus[port].slave != NULL;
}

/* the PCI irq level is the logical OR of the two channels */
static void via_sata_set_irq(void *opaque, int n, int level)
{
    ViaSATAState *s = opaque;

    if (level) {
        s->irq_level |= 1u << n;
    } else {
        s->irq_level &= ~(1u << n);
    }
    pci_set_irq(PCI_DEVICE(&s->parent_obj), s->irq_level != 0);
}

static uint64_t via_sata_scr_read(void *opaque, hwaddr addr, unsigned size)
{
    ViaSATAState *s = opaque;
    int port = addr / VIA_SATA_SCR_PORT_SIZE;
    int reg = (addr % VIA_SATA_SCR_PORT_SIZE) / 4;

    if (port > 1 || reg > 2) {
        return 0;
    }

    uint64_t val;

    switch (reg) {
    case VIA_SATA_SCR_STATUS:
        /* DET=3 (device present and phy ready), SPD=1, IPM=1 */
        val = via_sata_link_up(s, port) ? 0x113 : 0;
        break;
    case VIA_SATA_SCR_CONTROL:
        val = s->scr_control[port];
        break;
    default:
        val = 0;
        break;
    }
    trace_via_sata_scr_read(port, reg, val);
    return val;
}

static void via_sata_scr_write(void *opaque, hwaddr addr,
                               uint64_t val, unsigned size)
{
    ViaSATAState *s = opaque;
    int port = addr / VIA_SATA_SCR_PORT_SIZE;
    int reg = (addr % VIA_SATA_SCR_PORT_SIZE) / 4;

    if (port > 1) {
        return;
    }

    trace_via_sata_scr_write(port, reg, val);
    if (reg == VIA_SATA_SCR_CONTROL) {
        s->scr_control[port] = val;
    }
}

static const MemoryRegionOps via_sata_scr_ops = {
    .read = via_sata_scr_read,
    .write = via_sata_scr_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

static void via_sata_reset(DeviceState *dev)
{
    PCIIDEState *d = PCI_IDE(dev);
    PCIDevice *pd = PCI_DEVICE(dev);
    uint8_t *pci_conf = pd->config;
    int i;

    for (i = 0; i < ARRAY_SIZE(d->bus); i++) {
        ide_bus_reset(&d->bus[i], IDE_RESET_HARDWARE);
    }

    /* Native-mode SATA controller: BARs 0-5 are used directly. */
    pci_config_set_prog_interface(pci_conf, 0x00);
    pci_config_set_interrupt_pin(pci_conf, 1);
    pci_set_word(pci_conf + PCI_COMMAND,
                 PCI_COMMAND_IO | PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER);
    pci_set_word(pci_conf + PCI_STATUS, PCI_STATUS_DEVSEL_MEDIUM);

    /*
     * SATA control registers, as programmed by a PC BIOS before handing
     * the controller to the OS.  The Windows VIA RAID driver expects the
     * channels to be enabled here; the Linux sata_via driver programs
     * these bits itself, but the Windows driver only reads them back.
     */
    pci_conf[0x40] = 0x03; /* SATA channel enable: both ports */
    pci_conf[0x41] = 0x03; /* SATA interrupt gate: both ports */
    pci_conf[0x42] = 0xf0; /* native mode: all four task files */
    pci_conf[0x52] |= 0x04; /* VT6420 FIFO watermark workaround */

    /* IDE timing registers, as programmed by a PC BIOS. */
    pci_set_long(pci_conf + 0x50, 0xa8a8a8a8);
    pci_set_long(pci_conf + 0x54, 0x00000004);
}

static void via_sata_realize(PCIDevice *dev, Error **errp)
{
    PCIIDEState *d = PCI_IDE(dev);
    ViaSATAState *s = container_of(d, ViaSATAState, parent_obj);
    DeviceState *ds = DEVICE(dev);
    int i;

    pci_config_set_interrupt_pin(dev->config, 1);

    /*
     * The Windows VIA RAID driver switches the controller to the native
     * programming interface by writing the class-code dword at 0x08
     * (prog-if 0x80 -> 0x8f).  Real VT6420 hardware honours that write;
     * QEMU marks the class/revision bytes read-only by default, so let
     * the prog-if byte through explicitly.
     */
    dev->wmask[PCI_CLASS_PROG] = 0xff;
    dev->cmask[PCI_CLASS_PROG] = 0x00;

    memory_region_init_io(&d->data_bar[0], OBJECT(d), &pci_ide_data_le_ops,
                          &d->bus[0], "vt6420-sata0-data", 8);
    pci_register_bar(dev, 0, PCI_BASE_ADDRESS_SPACE_IO, &d->data_bar[0]);

    memory_region_init_io(&d->cmd_bar[0], OBJECT(d), &pci_ide_cmd_le_ops,
                          &d->bus[0], "vt6420-sata0-cmd", 4);
    pci_register_bar(dev, 1, PCI_BASE_ADDRESS_SPACE_IO, &d->cmd_bar[0]);

    memory_region_init_io(&d->data_bar[1], OBJECT(d), &pci_ide_data_le_ops,
                          &d->bus[1], "vt6420-sata1-data", 8);
    pci_register_bar(dev, 2, PCI_BASE_ADDRESS_SPACE_IO, &d->data_bar[1]);

    memory_region_init_io(&d->cmd_bar[1], OBJECT(d), &pci_ide_cmd_le_ops,
                          &d->bus[1], "vt6420-sata1-cmd", 4);
    pci_register_bar(dev, 3, PCI_BASE_ADDRESS_SPACE_IO, &d->cmd_bar[1]);

    bmdma_setup_bar(d);
    pci_register_bar(dev, 4, PCI_BASE_ADDRESS_SPACE_IO, &d->bmdma_bar);

    memory_region_init_io(&s->scr_bar, OBJECT(d), &via_sata_scr_ops, s,
                          "vt6420-sata-scr", 2 * VIA_SATA_SCR_PORT_SIZE);
    /*
     * On the VT6420 all six BARs, including the 256-byte SATA
     * status/control window in BAR 5, live in I/O space.  The Windows
     * viamraid driver enumerates them as I/O resources and accesses the
     * SCRs with IN/OUT; exposing BAR5 as memory makes it read an
     * unassigned port (0xff), which is interpreted as a device having
     * DET=0xf on every channel and makes HwInitialize fail.
     */
    pci_register_bar(dev, 5, PCI_BASE_ADDRESS_SPACE_IO, &s->scr_bar);

    qdev_init_gpio_in_named_with_opaque(ds, via_sata_set_irq, s,
                                        "ide-irq", ARRAY_SIZE(d->bus));

    for (i = 0; i < ARRAY_SIZE(d->bus); i++) {
        ide_bus_init(&d->bus[i], sizeof(d->bus[i]), ds, i, 1);
        d->bus[i].is_sata = true;
        /*
         * Both ports share the single PCI INTx line, so OR their levels
         * together instead of letting each bus drive the line directly.
         */
        ide_bus_init_output_irq(&d->bus[i],
                                qdev_get_gpio_in_named(ds, "ide-irq", i));
        bmdma_init(&d->bus[i], &d->bmdma[i], d);
        ide_bus_register_restart_cb(&d->bus[i]);
    }
}

static void via_sata_exitfn(PCIDevice *dev)
{
    PCIIDEState *d = PCI_IDE(dev);
    unsigned i;

    for (i = 0; i < ARRAY_SIZE(d->bmdma); ++i) {
        memory_region_del_subregion(&d->bmdma_bar, &d->bmdma[i].extra_io);
        memory_region_del_subregion(&d->bmdma_bar, &d->bmdma[i].addr_ioport);
    }
}

static void via_sata_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    PCIDeviceClass *k = PCI_DEVICE_CLASS(klass);

    device_class_set_legacy_reset(dc, via_sata_reset);
    dc->vmsd = &vmstate_ide_pci;
    /* Reason: part of the VT8237 southbridge, needs to be wired up */
    dc->user_creatable = false;
    set_bit(DEVICE_CATEGORY_STORAGE, dc->categories);

    k->realize = via_sata_realize;
    k->exit = via_sata_exitfn;
    k->vendor_id = PCI_VENDOR_ID_VIA;
    k->device_id = PCI_DEVICE_ID_VIA_8237_SATA;
    k->subsystem_vendor_id = PCI_VENDOR_ID_VIA;
    k->subsystem_id = PCI_DEVICE_ID_VIA_8237_SATA;
    k->revision = 0x80;
    k->class_id = PCI_CLASS_STORAGE_RAID;
}

static const TypeInfo via_sata_info = {
    .name          = TYPE_VT6420_SATA,
    .parent        = TYPE_PCI_IDE,
    .instance_size = sizeof(ViaSATAState),
    .class_init    = via_sata_class_init,
};

static void via_ide_register_types(void)
{
    type_register_static(&via_ide_info);
    type_register_static(&via_sata_info);
}

type_init(via_ide_register_types)
