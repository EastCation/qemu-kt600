/*
 * ATI RV350 (Radeon 9600 Pro) PCI device
 *
 * Phase 1 provides the PCI identity, BAR layout, VRAM backing and a
 * register-backed MMIO core.  Display, 2D, CP and 3D are added by later
 * phases.  This file is the only place that knows about QEMU's PCI device
 * lifecycle for the RV350.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "rv350.h"
#include "hw/core/qdev-properties.h"
#include "hw/pci/pci.h"
#include "qapi/error.h"
#include "qemu/module.h"
#include "qemu/log.h"

static void rv350_reset(DeviceState *dev)
{
    RV350State *s = RV350_VGA(dev);

    vga_common_reset(&s->vga);
    rv350_regs_reset(s);
    rv350_display_reset(s);
    pci_set_irq(&s->pci_dev, 0);
}

static void rv350_exit(PCIDevice *dev)
{
    RV350State *s = RV350_VGA(dev);

    rv350_display_cleanup(s);
}

static void rv350_realize(PCIDevice *dev, Error **errp)
{
    RV350State *s = RV350_VGA(dev);

    /*
     * vga_common_init() allocates the shared VRAM ramblock used by both the
     * legacy VGA aperture and BAR0.  vga_init() installs the legacy VGA I/O
     * ports and 0xa0000 aperture; the RV350 MMIO register file is independent
     * of those legacy ports.
     */
    if (!vga_common_init(&s->vga, OBJECT(s), errp)) {
        return;
    }

    vga_init(&s->vga, OBJECT(s), pci_address_space(dev),
             pci_address_space_io(dev), false);
    rv350_display_init_legacy_io(s, dev);
    vga_common_reset(&s->vga);

    s->i2cbus = i2c_init_bus(DEVICE(s), "rv350.ddc");
    s->vga.debug_mem = s->debug;
    bitbang_i2c_init(&s->bbi2c, s->i2cbus);
    i2c_slave_set_address(I2C_SLAVE(&s->i2cddc), 0x50);
    qdev_realize(DEVICE(&s->i2cddc), BUS(s->i2cbus), &error_abort);

    memory_region_init_io(&s->mmio, OBJECT(s), &rv350_mmio_ops, s,
                          "rv350.mmio", RV350_MMIO_SIZE);
    memory_region_init_alias(&s->io, OBJECT(s), "rv350.io", &s->mmio, 0,
                             RV350_IO_SIZE);

    /*
     * RV350 PCI BARs:
     *   BAR0: 128 MiB framebuffer aperture (prefetchable)
     *   BAR1: 256 byte I/O aperture (alias of the first MMIO dwords)
     *   BAR2: 64 KiB MMIO register aperture
     *   ROM:  supplied by the user with romfile=... when a VBIOS is available
     */
    rv350_memory_init(s);
    pci_register_bar(dev, 0, PCI_BASE_ADDRESS_MEM_PREFETCH, &s->aperture);
    pci_register_bar(dev, 1, PCI_BASE_ADDRESS_SPACE_IO, &s->io);
    pci_register_bar(dev, 2, PCI_BASE_ADDRESS_SPACE_MEMORY, &s->mmio);

    dev->config[PCI_INTERRUPT_PIN] = RV350_PCI_INTERRUPT_PIN;

    rv350_display_init(s);
    rv350_regs_reset(s);
    rv350_display_reset(s);
}

static uint32_t rv350_config_read(PCIDevice *d, uint32_t addr, int len)
{
    RV350State *s = RV350_VGA(d);
    uint32_t value = pci_default_read_config(d, addr, len);

    if (s->debug) {
        qemu_log_mask(LOG_UNIMP,
                      "rv350[%" PRId64 "ns]: PCI config read "
                      "addr=0x%02x width=%d data=0x%08x\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),
                      addr, len, value);
    }
    return value;
}

static void rv350_config_write(PCIDevice *d, uint32_t addr, uint32_t value,
                               int len)
{
    RV350State *s = RV350_VGA(d);

    if (s->debug) {
        qemu_log_mask(LOG_UNIMP,
                      "rv350[%" PRId64 "ns]: PCI config write "
                      "addr=0x%02x width=%d data=0x%08x\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),
                      addr, len, value);
    }
    pci_default_write_config(d, addr, value, len);
}

static const Property rv350_properties[] = {
    DEFINE_PROP_UINT32("vgamem_mb", RV350State, vga.vram_size_mb,
                       RV350_VRAM_SIZE_MB_DEFAULT),
    DEFINE_PROP_BOOL("x-debug", RV350State, debug, false),
    DEFINE_EDID_PROPERTIES(RV350State, i2cddc.edid_info),
};

static void rv350_init(Object *o)
{
    RV350State *s = RV350_VGA(o);

    object_initialize_child(o, "edid", &s->i2cddc, TYPE_I2CDDC);
}

static void rv350_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    PCIDeviceClass *k = PCI_DEVICE_CLASS(klass);

    device_class_set_legacy_reset(dc, rv350_reset);
    device_class_set_props(dc, rv350_properties);

    dc->desc = "ATI Radeon 9600 Pro (RV350 PCI, experimental; supply romfile=)";
    dc->hotpluggable = false;
    set_bit(DEVICE_CATEGORY_DISPLAY, dc->categories);

    k->class_id = PCI_CLASS_DISPLAY_VGA;
    k->vendor_id = RV350_PCI_VENDOR_ID;
    k->device_id = RV350_PCI_DEVICE_ID;
    k->revision = RV350_PCI_REVISION;
    k->subsystem_vendor_id = RV350_PCI_SUBSYSTEM_VENDOR_ID;
    k->subsystem_id = RV350_PCI_SUBSYSTEM_ID;
    k->config_read = rv350_config_read;
    k->config_write = rv350_config_write;
    k->realize = rv350_realize;
    k->exit = rv350_exit;
}

static const TypeInfo rv350_info = {
    .name = TYPE_RV350_VGA,
    .parent = TYPE_PCI_DEVICE,
    .instance_size = sizeof(RV350State),
    .instance_init = rv350_init,
    .class_init = rv350_class_init,
    .interfaces = (const InterfaceInfo[]) {
        { INTERFACE_CONVENTIONAL_PCI_DEVICE },
        { },
    },
};

static void rv350_register_types(void)
{
    type_register_static(&rv350_info);
}

type_init(rv350_register_types)
