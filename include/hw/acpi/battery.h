/*
 * ACPI Control Method Battery (PNP0C0A)
 *
 * This is part of the personal MoeRain C-KT600L fork of QEMU and is not
 * intended for upstream inclusion.
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 */

#ifndef HW_ACPI_BATTERY_H
#define HW_ACPI_BATTERY_H

#include "hw/acpi/aml-build.h"
#include "qapi/error.h"

#define TYPE_BATTERY "battery"

/*
 * GPE0 bit used to tell the guest that the battery state changed.  Bit 0
 * is the only one not already claimed by another QEMU ACPI event (PCI
 * hotplug uses bit 1, CPU hotplug bit 2, memory hotplug bit 3, NVDIMM
 * bit 4 and VM generation ID bit 5).
 */
#define BATTERY_GPE_BIT 0

/* Design data reported through _BIF. */
#define BATTERY_DESIGN_CAPACITY  4400  /* mAh */
#define BATTERY_DESIGN_VOLTAGE   10800 /* mV */

/* I/O port window through which the DSDT reads the battery state. */
#define BATTERY_IO_BASE 0x0b00
#define BATTERY_IO_SIZE 16

typedef struct BatteryStatus {
    uint32_t charge;        /* remaining charge, percent */
    bool charging;
    bool present;
} BatteryStatus;

/* Append the PNP0C0A device and its GPE handler to the DSDT. */
void build_battery_aml(Aml *table);

/* Monitor-facing state accessors. */
bool battery_get_status(BatteryStatus *status);
void battery_set_charging(bool charging, Error **errp);
void battery_set_charge(uint32_t charge, Error **errp);

#endif /* HW_ACPI_BATTERY_H */
