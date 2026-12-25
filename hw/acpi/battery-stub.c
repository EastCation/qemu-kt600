/*
 * Stubs for the ACPI battery device, for builds without ACPI support.
 *
 * This is part of the personal MoeRain C-KT600L fork of QEMU and is not
 * intended for upstream inclusion.
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 */

#include "qemu/osdep.h"
#include "hw/acpi/battery.h"

void build_battery_aml(Aml *table)
{
}

bool battery_get_status(BatteryStatus *status)
{
    return false;
}

void battery_set_charging(bool charging, Error **errp)
{
    error_setg(errp, "ACPI battery support is not available in this build");
}

void battery_set_charge(uint32_t charge, Error **errp)
{
    error_setg(errp, "ACPI battery support is not available in this build");
}
