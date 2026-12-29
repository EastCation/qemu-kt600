/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef QEMU_NET_PPPOE_H
#define QEMU_NET_PPPOE_H

#include "qapi/qapi-types-net.h"

typedef struct PppoeState PppoeState;
typedef void (*PppoeSend)(void *opaque, const uint8_t *buf, size_t len);

PppoeState *pppoe_new(const NetdevPppoeOptions *opts, PppoeSend to_guest,
                      PppoeSend to_slirp, void *opaque, Error **errp);
void pppoe_free(PppoeState *s);
void pppoe_input(PppoeState *s, const uint8_t *buf, size_t len);
void pppoe_output(PppoeState *s, const uint8_t *buf, size_t len);

#endif
