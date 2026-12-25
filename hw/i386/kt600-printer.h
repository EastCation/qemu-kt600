/*
 * Virtual ESC/P dot-matrix printer for the MoeRain C-KT600L machine.
 *
 * Local fork, not intended for upstream.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HW_I386_KT600_PRINTER_H
#define HW_I386_KT600_PRINTER_H

#include "qapi/error.h"

void kt600_printer_attach(Error **errp);

#endif
