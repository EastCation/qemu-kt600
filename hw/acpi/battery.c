/*
 * ACPI Control Method Battery (PNP0C0A)
 *
 * Emulates a single smart battery for the MoeRain C-KT600L machine.  The
 * guest-visible state lives in a small I/O port window which the DSDT
 * exposes through _STA / _BIF / _BST, so Windows and Linux see a real
 * Control Method Battery instead of nothing at all.
 *
 * This is part of the personal MoeRain C-KT600L fork of QEMU and is not
 * intended for upstream inclusion.
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 */

#include "qemu/osdep.h"
#include "hw/acpi/battery.h"
#include "hw/acpi/acpi.h"
#include "hw/acpi/acpi_dev_interface.h"
#include "hw/core/boards.h"
#include "hw/core/qdev-properties.h"
#include "hw/isa/vt82c686.h"
#include "migration/vmstate.h"
#include "qemu/module.h"
#include "system/address-spaces.h"
#include "trace.h"

/* Register offsets inside the I/O port window. */
#define BAT_REG_STATUS   0x00   /* bit0 discharging, bit1 charging, bit2 critical */
#define BAT_REG_PRESENT  0x01
#define BAT_REG_REMAIN   0x02   /* 16-bit remaining capacity, mAh */
#define BAT_REG_RATE     0x04   /* 16-bit present rate, mA */
#define BAT_REG_VOLTAGE  0x06   /* 16-bit present voltage, mV */

/* Rough numbers for a 10.8 V, 4400 mAh 6-cell pack. */
#define BATTERY_CHARGE_RATE     2800 /* mA while charging */
#define BATTERY_DISCHARGE_RATE  1200 /* mA while on battery */

#define BATTERY_CRITICAL_CHARGE 3    /* percent */

OBJECT_DECLARE_SIMPLE_TYPE(BatteryState, BATTERY)

struct BatteryState {
    DeviceState parent_obj;

    MemoryRegion io;
    uint32_t iobase;

    /* guest-visible state, settable with the HMP "change battery" command */
    uint32_t charge;
    bool charging;
    bool present;
};

/* Only a single battery is supported; it is created from the command line. */
static BatteryState *battery_dev;

static void battery_fill_regs(BatteryState *s, uint8_t *regs)
{
    uint32_t remain, rate;
    uint8_t status = 0;

    memset(regs, 0, BATTERY_IO_SIZE);
    if (!s->present) {
        return;
    }

    regs[BAT_REG_PRESENT] = 1;
    remain = s->charge * BATTERY_DESIGN_CAPACITY / 100;

    if (s->charge < 100) {
        if (s->charging) {
            status |= 0x2;      /* discharging bit is 0, charging bit is 1 */
            rate = BATTERY_CHARGE_RATE;
        } else {
            status |= 0x1;
            rate = BATTERY_DISCHARGE_RATE;
        }
    } else {
        rate = 0;               /* fully charged, neither charging nor draining */
    }
    if (s->charge <= BATTERY_CRITICAL_CHARGE) {
        status |= 0x4;
    }

    regs[BAT_REG_STATUS] = status;
    regs[BAT_REG_REMAIN] = remain & 0xff;
    regs[BAT_REG_REMAIN + 1] = remain >> 8;
    regs[BAT_REG_RATE] = rate & 0xff;
    regs[BAT_REG_RATE + 1] = rate >> 8;
    regs[BAT_REG_VOLTAGE] = BATTERY_DESIGN_VOLTAGE & 0xff;
    regs[BAT_REG_VOLTAGE + 1] = BATTERY_DESIGN_VOLTAGE >> 8;
}

static uint64_t battery_io_read(void *opaque, hwaddr addr, unsigned size)
{
    BatteryState *s = opaque;
    uint8_t regs[BATTERY_IO_SIZE];
    uint64_t val = 0;
    unsigned i;

    battery_fill_regs(s, regs);
    for (i = 0; i < size && addr + i < BATTERY_IO_SIZE; i++) {
        val |= (uint64_t)regs[addr + i] << (8 * i);
    }
    trace_battery_io_read((uint32_t)addr, (uint32_t)val);
    return val;
}

static void battery_io_write(void *opaque, hwaddr addr, uint64_t val,
                             unsigned size)
{
    /* All registers are read-only; writes are simply ignored. */
    trace_battery_io_write((uint32_t)addr, (uint32_t)val);
}

static const MemoryRegionOps battery_io_ops = {
    .read = battery_io_read,
    .write = battery_io_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
    .valid = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
};

static void battery_notify(void)
{
    Object *pm = object_resolve_type_unambiguous(TYPE_VIA_PM, NULL);

    if (pm) {
        acpi_send_event(DEVICE(pm), ACPI_BATTERY_STATUS);
    }
}

static void battery_realize(DeviceState *dev, Error **errp)
{
    BatteryState *s = BATTERY(dev);

    if (!object_dynamic_cast(qdev_get_machine(), MACHINE_TYPE_NAME("kt600"))) {
        error_setg(errp, "battery: only the kt600 machine is supported");
        return;
    }
    if (s->charge > 100) {
        error_setg(errp, "battery: 'charge' must be between 0 and 100");
        return;
    }
    if (s->iobase > UINT16_MAX - (BATTERY_IO_SIZE - 1)) {
        error_setg(errp, "battery: I/O window must fit within 16-bit port space");
        return;
    }
    if (battery_dev) {
        error_setg(errp, "battery: only one battery is supported");
        return;
    }

    memory_region_init_io(&s->io, OBJECT(s), &battery_io_ops, s,
                          "acpi-battery", BATTERY_IO_SIZE);
    memory_region_add_subregion(get_system_io(), s->iobase, &s->io);

    battery_dev = s;
}

static const Property battery_properties[] = {
    DEFINE_PROP_UINT32("iobase", BatteryState, iobase, BATTERY_IO_BASE),
    DEFINE_PROP_UINT32("charge", BatteryState, charge, 100),
    DEFINE_PROP_BOOL("charging", BatteryState, charging, false),
    DEFINE_PROP_BOOL("present", BatteryState, present, true),
};

static const VMStateDescription vmstate_battery = {
    .name = TYPE_BATTERY,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(charge, BatteryState),
        VMSTATE_BOOL(charging, BatteryState),
        VMSTATE_BOOL(present, BatteryState),
        VMSTATE_END_OF_LIST()
    },
};

static void battery_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = battery_realize;
    dc->desc = "ACPI control method battery";
    dc->hotpluggable = false;
    device_class_set_props(dc, battery_properties);
    dc->vmsd = &vmstate_battery;
    set_bit(DEVICE_CATEGORY_MISC, dc->categories);
}

static const TypeInfo battery_info = {
    .name          = TYPE_BATTERY,
    .parent        = TYPE_DEVICE,
    .instance_size = sizeof(BatteryState),
    .class_init    = battery_class_init,
};

static void battery_register_types(void)
{
    type_register_static(&battery_info);
}

type_init(battery_register_types)

bool battery_get_status(BatteryStatus *status)
{
    if (!battery_dev) {
        return false;
    }
    status->charge = battery_dev->charge;
    status->charging = battery_dev->charging;
    status->present = battery_dev->present;
    return true;
}

void battery_set_charging(bool charging, Error **errp)
{
    if (!battery_dev) {
        error_setg(errp, "no battery device was created");
        return;
    }
    battery_dev->charging = charging;
    battery_notify();
}

void battery_set_charge(uint32_t charge, Error **errp)
{
    if (!battery_dev) {
        error_setg(errp, "no battery device was created");
        return;
    }
    if (charge > 100) {
        error_setg(errp, "battery charge must be between 0 and 100");
        return;
    }
    battery_dev->charge = charge;
    battery_notify();
}

static void build_battery_device(Aml *scope, uint32_t iobase)
{
    const char *const status_fields[] = { "BSTS", "BPRT", "BRCP", "BVLT" };
    Aml *dev = aml_device("BAT0");
    Aml *method, *field, *pkg, *ifctx;
    Aml *status = aml_local(0);
    size_t i;

    aml_append(dev, aml_name_decl("_HID", aml_eisaid("PNP0C0A")));
    aml_append(dev, aml_name_decl("_UID", aml_int(1)));

    aml_append(dev, aml_operation_region("BATR", AML_SYSTEM_IO,
                                         aml_int(iobase), BATTERY_IO_SIZE));
    field = aml_field("BATR", AML_BYTE_ACC, AML_NOLOCK, AML_PRESERVE);
    aml_append(field, aml_named_field("BSTS", 8));  /* _BST state bits */
    aml_append(field, aml_named_field("BPRS", 8));  /* battery present */
    aml_append(field, aml_named_field("BRCP", 16)); /* remaining capacity */
    aml_append(field, aml_named_field("BPRT", 16)); /* present rate */
    aml_append(field, aml_named_field("BVLT", 16)); /* present voltage */
    aml_append(dev, field);

    method = aml_method("_STA", 0, AML_SERIALIZED);
    ifctx = aml_if(aml_equal(aml_name("BPRS"), aml_int(0)));
    aml_append(ifctx, aml_return(aml_int(0x0F)));
    aml_append(method, ifctx);
    aml_append(method, aml_return(aml_int(0x1F)));
    aml_append(dev, method);

    method = aml_method("_BIF", 0, AML_SERIALIZED);
    pkg = aml_package(13);
    aml_append(pkg, aml_int(1));                    /* power unit: mA */
    aml_append(pkg, aml_int(BATTERY_DESIGN_CAPACITY));
    aml_append(pkg, aml_int(BATTERY_DESIGN_CAPACITY));
    aml_append(pkg, aml_int(1));                    /* rechargeable */
    aml_append(pkg, aml_int(BATTERY_DESIGN_VOLTAGE));
    aml_append(pkg, aml_int(BATTERY_DESIGN_CAPACITY / 10)); /* warning */
    aml_append(pkg, aml_int(BATTERY_DESIGN_CAPACITY / 20)); /* low */
    aml_append(pkg, aml_int(BATTERY_DESIGN_CAPACITY / 100)); /* granularity 1 */
    aml_append(pkg, aml_int(BATTERY_DESIGN_CAPACITY / 100)); /* granularity 2 */
    aml_append(pkg, aml_string("C-KT600L"));        /* model number */
    aml_append(pkg, aml_string("0001"));            /* serial number */
    aml_append(pkg, aml_string("LION"));            /* battery type */
    aml_append(pkg, aml_string("MoeRain"));         /* OEM information */
    aml_append(method, aml_return(pkg));
    aml_append(dev, method);

    method = aml_method("_BST", 0, AML_SERIALIZED);
    /* XP needs the field values, not names embedded in the package. */
    pkg = aml_package(ARRAY_SIZE(status_fields));
    for (i = 0; i < ARRAY_SIZE(status_fields); i++) {
        aml_append(pkg, aml_int(0));
    }
    aml_append(method, aml_store(pkg, status));
    for (i = 0; i < ARRAY_SIZE(status_fields); i++) {
        aml_append(method, aml_store(aml_name("%s", status_fields[i]),
                                     aml_index(status, aml_int(i))));
    }
    aml_append(method, aml_return(status));
    aml_append(dev, method);

    aml_append(scope, dev);
}

void build_battery_aml(Aml *table)
{
    Aml *scope, *method;
    char gpe_name[8];

    if (!battery_dev) {
        return;
    }

    scope = aml_scope("\\_SB");
    build_battery_device(scope, battery_dev->iobase);
    aml_append(table, scope);

    /* Notify BAT0 (0x80 = battery state changed) when the GPE fires. */
    snprintf(gpe_name, sizeof(gpe_name), "_E%02X", BATTERY_GPE_BIT);
    scope = aml_scope("\\_GPE");
    method = aml_method(gpe_name, 0, AML_NOTSERIALIZED);
    aml_append(method, aml_notify(aml_name("\\_SB.BAT0"), aml_int(0x80)));
    aml_append(scope, method);
    aml_append(table, scope);
}
