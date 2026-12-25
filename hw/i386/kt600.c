/*
 * MoeRain C-KT600L: VIA KT600 north bridge + VT8237 south bridge,
 * Socket A / AMD Athlon motherboard.
 *
 * Local fork, not intended for upstream.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include CONFIG_DEVICES
#include "qemu/units.h"
#include "qapi/error.h"
#include "qapi/qapi-type-infos-common.h"
#include "qom/object.h"
#include "hw/core/boards.h"
#include "hw/i386/x86.h"
#include "target/i386/cpu-qom.h"
#include "hw/i386/pc.h"
#include "hw/pci-host/i440fx.h"
#include "hw/pci/pci.h"
#include "hw/pci/pci_ids.h"
#include "hw/isa/isa.h"
#include "hw/isa/vt82c686.h"
#include "hw/ide/pci.h"
#include "hw/core/irq.h"
#include "hw/intc/i8259.h"
#include "hw/core/sysbus.h"
#include "hw/i386/kvm/clock.h"
#include "system/kvm.h"
#include "system/tcg.h"
#include "system/whpx.h"
#include "system/reset.h"
#include "system/system.h"
#include "system/memory.h"
#include "qemu/error-report.h"
#include "kt600-printer.h"

/*
 * On real KT600/VT8237 boards the south bridge sits at 00:11.0 and its
 * functions occupy 00:11.1 .. 00:11.6.
 */
#define KT600_SOUTH_BRIDGE_DEVFN PCI_DEVFN(0x11, 0)

/*
 * Machine state.  The only board-specific knob so far is the integrated
 * MC'97 modem codec (PCI function 6 of the south bridge): its Linux
 * driver needs the full codec emulation and Windows has no driver for
 * it at all, so `-M kt600,mc97=off` hides it.
 */
typedef struct KT600MachineState {
    PCMachineState parent_obj;

    bool mc97_enabled;
    bool printer_enabled;
    bool fixed_irq_routing;
} KT600MachineState;

#define TYPE_KT600_MACHINE MACHINE_TYPE_NAME("kt600")

static KT600MachineState *kt600_machine_state(MachineState *machine)
{
    return (KT600MachineState *)machine;
}

/*
 * ISA IRQs the VT8237 routes PIRQ[A-D] to by default.  These match the
 * values SeaBIOS programs into a PIIX4 (pci_irqs[] in src/fw/pciinit.c).
 * The routing registers are reset to "disabled" by the hardware, so
 * firmware is expected to program them; we provide the same defaults the
 * guest would get from a PC BIOS to keep PCI interrupts working even with
 * firmware that does not know about VIA south bridges.
 */
#define KT600_PIRQA_IRQ 10
#define KT600_PIRQB_IRQ 10
#define KT600_PIRQC_IRQ 11
#define KT600_PIRQD_IRQ 11

/* PCI INTx line -> PIRQ input of the south bridge */
static int kt600_pci_slot_get_pirq(PCIDevice *pci_dev, int pci_intx)
{
    int slot_addend = PCI_SLOT(pci_dev->devfn) - 1;

    return (pci_intx + slot_addend) & 3;
}

static void kt600_pci_set_irq(void *opaque, int pirq, int level)
{
    qemu_set_irq(qdev_get_gpio_in_named(DEVICE(opaque), "pirq", pirq), level);
}

/*
 * The south bridge configuration registers that the firmware is supposed
 * to set up reset to their "disabled" values.  A real PC BIOS programs
 * them during POST; do the same on every machine reset so that the board
 * works with firmware that does not know about VIA south bridges.
 *
 * This has to run after the generic device reset (which is why it is
 * registered from a machine-init-done notifier).
 */
typedef struct KT600FirmwareDefaults {
    Notifier notifier;
    PCIDevice *via;
    PCIDevice *ide;
} KT600FirmwareDefaults;

static void kt600_firmware_defaults_reset(void *opaque)
{
    KT600FirmwareDefaults *d = opaque;
    uint16_t pci_irqs = (1u << KT600_PIRQA_IRQ) | (1u << KT600_PIRQB_IRQ) |
                        (1u << KT600_PIRQC_IRQ) | (1u << KT600_PIRQD_IRQ);

    /* PIRQ[A-D] -> ISA IRQ 10, 10, 11, 11 (same as a PC BIOS) */
    d->via->config[0x55] = KT600_PIRQA_IRQ << 4;
    d->via->config[0x56] = (KT600_PIRQC_IRQ << 4) | KT600_PIRQB_IRQ;
    d->via->config[0x57] = KT600_PIRQD_IRQ << 4;

    /* IDE chip enable: both channels on */
    d->ide->config[0x40] |= 0x03;

    /*
     * PCI INTx are level triggered, and a PC BIOS programs the 8259
     * edge/level registers accordingly.  Without that, an interrupt
     * edge that arrives while another device holds the same shared
     * line high is lost for good.
     */
    i8259_set_elcr(pci_irqs & 0xff, pci_irqs >> 8);
}

static void kt600_machine_done(Notifier *notifier, void *data)
{
    KT600FirmwareDefaults *d =
        container_of(notifier, KT600FirmwareDefaults, notifier);

    qemu_register_reset(kt600_firmware_defaults_reset, d);
}

static void kt600_init(MachineState *machine)
{
    KT600MachineState *kms = kt600_machine_state(machine);
    PCMachineState *pcms = PC_MACHINE(machine);
    PCMachineClass *pcmc = PC_MACHINE_GET_CLASS(pcms);
    X86MachineState *x86ms = X86_MACHINE(machine);
    MemoryRegion *system_memory = get_system_memory();
    MemoryRegion *system_io = get_system_io();
    MemoryRegion *ram_memory = machine->ram;
    MemoryRegion *pci_memory;
    Object *phb;
    ISABus *isa_bus;
    PCIDevice *via_pci;
    PCIDevice *ide;
    PCIDevice *sata;
    PCIDevice *ehci;
    BusState *usbbus;
    DeviceState *via;
    GSIState *gsi_state;
    uint64_t hole64_size;
    ram_addr_t lowmem;
    size_t i;

    assert(pcmc->pci_enabled);

    /*
     * Split RAM the same way the i440fx machines do: a chunk below 4G
     * (up to max-ram-below-4g, gigabyte aligned) and the rest above.
     */
    if (!pcms->max_ram_below_4g) {
        pcms->max_ram_below_4g = 0xe0000000; /* default: 3.5G */
    }
    lowmem = pcms->max_ram_below_4g;
    if (machine->ram_size >= pcms->max_ram_below_4g && pcmc->gigabyte_align) {
        if (lowmem > 0xc0000000) {
            lowmem = 0xc0000000;
        }
        if (lowmem & (1 * GiB - 1)) {
            warn_report("Large machine and max_ram_below_4g "
                        "(%" PRIu64 ") not a multiple of 1G; "
                        "possible bad performance.",
                        pcms->max_ram_below_4g);
        }
    }

    if (machine->ram_size >= lowmem) {
        x86ms->above_4g_mem_size = machine->ram_size - lowmem;
        x86ms->below_4g_mem_size = lowmem;
    } else {
        x86ms->above_4g_mem_size = 0;
        x86ms->below_4g_mem_size = machine->ram_size;
    }

    x86_cpus_init(x86ms, pcmc->default_cpu_version);

    if (kvm_enabled()) {
        kvmclock_create(pcmc->kvmclock_create_always);
    }

    /*
     * Stage 1 uses the i440fx host bridge for the memory controller and
     * PAM registers; only the south bridge is VIA.  A real KT600 north
     * bridge model replaces this later.
     */
    pci_memory = g_new(MemoryRegion, 1);
    memory_region_init(pci_memory, NULL, "pci", UINT64_MAX);

    phb = OBJECT(qdev_new(TYPE_I440FX_PCI_HOST_BRIDGE));
    object_property_add_child(OBJECT(machine), "i440fx", phb);
    object_property_set_link(phb, PCI_HOST_PROP_RAM_MEM,
                             OBJECT(ram_memory), &error_fatal);
    object_property_set_link(phb, PCI_HOST_PROP_PCI_MEM,
                             OBJECT(pci_memory), &error_fatal);
    object_property_set_link(phb, PCI_HOST_PROP_SYSTEM_MEM,
                             OBJECT(system_memory), &error_fatal);
    object_property_set_link(phb, PCI_HOST_PROP_IO_MEM,
                             OBJECT(system_io), &error_fatal);
    object_property_set_uint(phb, PCI_HOST_BELOW_4G_MEM_SIZE,
                             x86ms->below_4g_mem_size, &error_fatal);
    object_property_set_uint(phb, PCI_HOST_ABOVE_4G_MEM_SIZE,
                             x86ms->above_4g_mem_size, &error_fatal);
    object_property_set_str(phb, I440FX_HOST_PROP_PCI_TYPE,
                            TYPE_KT600_PCI_HOST_BRIDGE, &error_fatal);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(phb), &error_fatal);

    pcms->pcibus = PCI_BUS(qdev_get_child_bus(DEVICE(phb), "pci.0"));
    pci_bus_map_irqs(pcms->pcibus, kt600_pci_slot_get_pirq);

    hole64_size = object_property_get_uint(phb,
                                           PCI_HOST_PROP_PCI_HOLE64_SIZE,
                                           &error_abort);

    pc_memory_init(pcms, system_memory, pci_memory, hole64_size);

    gsi_state = pc_gsi_create(&x86ms->gsi, true);

    /*
     * VT8237 USB 2.0 (EHCI) at 00:10.3.  Its six ports are shared with
     * the three USB 1.1 controllers, which are created by the south
     * bridge below and must know the EHCI bus.
     */
    ehci = pci_new(PCI_DEVFN(0x10, 3), TYPE_VT8237_EHCI);
    DEVICE(ehci)->id = g_strdup("usb2");
    pci_realize_and_unref(ehci, pcms->pcibus, &error_fatal);
    usbbus = QLIST_FIRST(&ehci->qdev.child_bus);

    /* VT8237 style south bridge at 00:11.0 */
    via_pci = pci_new_multifunction(KT600_SOUTH_BRIDGE_DEVFN,
                                    TYPE_VT8237_ISA);
    if (!via_pci) {
        error_report("unable to create VIA south bridge");
        exit(1);
    }
    /* The machine provides the 8259 pair, like the PIIX machines do */
    object_property_set_bool(OBJECT(via_pci), "has-pic", false, &error_fatal);
    /* MC'97 modem codec: on unless the user asked for mc97=off */
    object_property_set_bool(OBJECT(via_pci), "has-mc97",
                             kms->mc97_enabled, &error_fatal);
    /*
     * Let pc_basic_device_init() create the PIT so that IRQ0 and the
     * PC speaker port (0x61, used by the PM timer rate check) exist.
     */
    object_property_set_bool(OBJECT(via_pci), "has-pit", false, &error_fatal);
    /* Wire the three UHCIs up as companions of the EHCI controller */
    object_property_set_str(OBJECT(via_pci), "uhci-masterbus", usbbus->name,
                            &error_fatal);
    via = DEVICE(via_pci);

    /*
     * ISA IRQs go out through the bridge's "isa-irqs" GPIOs into the
     * machine GSI array, i.e. to both the 8259 pair and the IOAPIC.
     * This must happen before realize so that the PIT, DMA and RTC
     * created by the bridge capture the connected lines.
     */
    for (i = 0; i < ISA_NUM_IRQS; i++) {
        qdev_connect_gpio_out_named(via, "isa-irqs", i, x86ms->gsi[i]);
    }
    pci_realize_and_unref(via_pci, pcms->pcibus, &error_fatal);

    /* PCI INTx are routed through the south bridge PIRQ inputs */
    pci_bus_irqs(pcms->pcibus, kt600_pci_set_irq, via, PCI_NUM_PINS);

    /* VT8237 SATA (VT6420) at 00:0f.0 */
    sata = pci_new(PCI_DEVFN(0x0f, 0), TYPE_VT6420_SATA);
    DEVICE(sata)->id = g_strdup("sata");
    pci_realize_and_unref(sata, pcms->pcibus, &error_fatal);

    /*
     * These south bridge registers reset to "disabled" and are normally
     * programmed by the firmware during POST.  Our PC BIOS does not know
     * VIA south bridges yet, so apply PC-style defaults both now and on
     * every reset.
     */
    ide = PCI_DEVICE(object_resolve_path_component(OBJECT(via), "ide"));
    assert(ide);

    KT600FirmwareDefaults *fw = g_new0(KT600FirmwareDefaults, 1);
    fw->notifier.notify = kt600_machine_done;
    fw->via = via_pci;
    fw->ide = ide;
    kt600_firmware_defaults_reset(fw);
    qemu_add_machine_init_done_notifier(&fw->notifier);

    isa_bus = ISA_BUS(qdev_get_child_bus(via, "isa.0"));
    x86ms->rtc = ISA_DEVICE(object_resolve_path_component(OBJECT(via), "rtc"));
    assert(x86ms->rtc);

    pc_i8259_create(isa_bus, gsi_state->i8259_irq);
    kt600_firmware_defaults_reset(fw);
    ioapic_init_gsi(gsi_state, phb);

    pci_ide_create_devs(ide);
    pcms->idebus[0] = qdev_get_child_bus(DEVICE(ide), "ide.0");
    pcms->idebus[1] = qdev_get_child_bus(DEVICE(ide), "ide.1");

    if (tcg_enabled()) {
        x86_register_ferr_irq(x86ms->gsi[13]);
    }

    pc_vga_init(isa_bus, pcms->pcibus);

    if (kms->printer_enabled && qemu_parallel_is_default()) {
        kt600_printer_attach(&error_fatal);
    }

    pc_basic_device_init(pcms, isa_bus, x86ms->gsi, x86ms->rtc,
                         !MACHINE_CLASS(pcmc)->no_floppy, 0x4);

    pc_nic_init(pcmc, isa_bus, pcms->pcibus);
}

static const char *kt600_get_default_cpu_type(const MachineState *ms)
{
    /*
     * WHPX runs the guest on the host CPU and can expose its full
     * feature set.  The authentic Socket A model hides SSE2 and newer
     * instructions, which makes the Windows display driver fall back to
     * much slower code paths (visible as a low refresh rate even though
     * the mode is reported as 60/70 Hz).  Keep the Athlon XP model for
     * TCG, which is the default and the authentic 32-bit target, and use
     * the host CPU whenever WHPX acceleration is active.
     */
    (void)ms;

    if (whpx_enabled()) {
        return X86_CPU_TYPE_NAME("host");
    }

    return X86_CPU_TYPE_NAME("athlon-xp");
}

static void kt600_machine_options(MachineClass *m)
{
    PCMachineClass *pcmc = PC_MACHINE_CLASS(m);

    pcmc->pci_root_uid = 0;
    pcmc->default_cpu_version = 1;
    /* Socket A: Athlon XP 2500+ (Barton) under TCG; host CPU under WHPX */
    m->get_default_cpu_type = kt600_get_default_cpu_type;

    m->family = "kt600";
    m->desc = "MoeRain C-KT600L (VIA KT600 + VT8237)";
    m->default_machine_opts = "firmware=bios-256k.bin";
    m->default_display = "std";
    m->default_nic = "rtl8139";
    m->no_floppy = !module_object_class_by_name("isa-fdc");
    m->no_parallel = !module_object_class_by_name("isa-parallel");
}

static bool kt600_get_mc97(Object *obj, Error **errp)
{
    return ((KT600MachineState *)obj)->mc97_enabled;
}

static void kt600_set_mc97(Object *obj, bool value, Error **errp)
{
    ((KT600MachineState *)obj)->mc97_enabled = value;
}

static bool kt600_get_printer(Object *obj, Error **errp)
{
    return ((KT600MachineState *)obj)->printer_enabled;
}

static void kt600_set_printer(Object *obj, bool value, Error **errp)
{
    ((KT600MachineState *)obj)->printer_enabled = value;
}

static bool kt600_get_fixed_irq_routing(Object *obj, Error **errp)
{
    return ((KT600MachineState *)obj)->fixed_irq_routing;
}

static void kt600_set_fixed_irq_routing(Object *obj, bool value, Error **errp)
{
    ((KT600MachineState *)obj)->fixed_irq_routing = value;
}

static void kt600_machine_instance_init(Object *obj)
{
    /* Real boards have the codec; keep it enabled unless asked otherwise */
    ((KT600MachineState *)obj)->mc97_enabled = true;
    /* The default LPT1 backend prints to ./output/printer-*.pdf */
    ((KT600MachineState *)obj)->printer_enabled = true;
}

static void kt600_machine_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    kt600_machine_options(mc);
    mc->init = kt600_init;

    object_class_property_add_bool(oc, "mc97",
                                   kt600_get_mc97, kt600_set_mc97);
    object_class_property_set_description(oc, "mc97",
        "Enable/disable the VT8237 MC'97 modem codec (default: on)");
    object_class_property_add_bool(oc, "printer",
                                   kt600_get_printer, kt600_set_printer);
    object_class_property_set_description(oc, "printer",
        "Enable/disable the virtual LPT1 PDF printer (default: on)");
    object_class_property_add_bool(oc, "x-via-fixed-irq-routing",
        kt600_get_fixed_irq_routing, kt600_set_fixed_irq_routing);
    object_class_property_set_description(oc, "x-via-fixed-irq-routing",
        "Local diagnostic: describe default PCI IRQs directly in ACPI");
}

static const TypeInfo kt600_machine_type = {
    .name          = TYPE_KT600_MACHINE,
    .parent        = TYPE_PC_MACHINE,
    .instance_size = sizeof(KT600MachineState),
    .instance_init = kt600_machine_instance_init,
    .class_init    = kt600_machine_class_init,
};

static void kt600_machine_register(void)
{
    type_register_static(&kt600_machine_type);
}

type_init(kt600_machine_register)
