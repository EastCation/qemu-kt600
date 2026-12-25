/*
 * Roland MPU-401 MIDI interface (ISA, UART mode) for the MoeRain
 * C-KT600L machine.
 *
 * The guest sees the classic two-port interface at 0x330/0x331.  Data
 * written in UART mode is forwarded to a host MIDI output selected with
 * the "output" property (WinMM device number); when the property is not
 * given the user is asked at startup.
 *
 * This file is part of the MoeRain C-KT600L personal fork and must not
 * be submitted to QEMU upstream.  See NOTICE.md.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/isa/isa.h"
#include "hw/audio/midiout.h"
#include "qapi/error.h"
#include "qemu/bitops.h"
#include "qemu/error-report.h"
#include "qemu/module.h"
#include "qom/object.h"
#include "trace.h"

#define TYPE_MPU401 "mpu401"
OBJECT_DECLARE_SIMPLE_TYPE(MPU401State, MPU401)

#define MPU401_FIFO_SIZE 8

/* Answers the real MPU-401 queues after a reset / version request. */
#define MPU401_ACK          0xfe
#define MPU401_VERSION      0x15
#define MPU401_REVISION     0x01

struct MPU401State {
    ISADevice parent_obj;

    MemoryRegion ioport;
    qemu_irq pic;
    uint32_t iobase;
    uint32_t irq_num;
    int32_t output;

    MidiOut *midi;

    bool uart_mode;
    uint8_t fifo[MPU401_FIFO_SIZE];
    int fifo_r;
    int fifo_w;
    int fifo_n;
};

static void mpu401_fifo_push(MPU401State *s, uint8_t value)
{
    if (s->fifo_n == MPU401_FIFO_SIZE) {
        return;
    }
    if (s->fifo_n == 0) {
        qemu_irq_raise(s->pic);
    }
    s->fifo[s->fifo_w] = value;
    s->fifo_w = (s->fifo_w + 1) % MPU401_FIFO_SIZE;
    s->fifo_n++;
}

static uint8_t mpu401_fifo_pop(MPU401State *s)
{
    uint8_t value;

    if (s->fifo_n == 0) {
        /* Matches the MPU-401, which returns an ACK when idle. */
        return MPU401_ACK;
    }

    value = s->fifo[s->fifo_r];
    s->fifo_r = (s->fifo_r + 1) % MPU401_FIFO_SIZE;
    s->fifo_n--;
    if (s->fifo_n == 0) {
        qemu_irq_lower(s->pic);
    }
    return value;
}

static void mpu401_clear_fifo(MPU401State *s)
{
    s->fifo_r = 0;
    s->fifo_w = 0;
    s->fifo_n = 0;
    qemu_irq_lower(s->pic);
}

static uint64_t mpu401_read(void *opaque, hwaddr addr, unsigned size)
{
    MPU401State *s = opaque;
    uint8_t value;

    if (addr == 0) {
        /* Data port. */
        value = mpu401_fifo_pop(s);
    } else {
        /*
         * Status port: bits 7..6 are active low.  Bit 7 clear means a
         * byte is waiting for the guest, bit 6 clear means it may write.
         */
        value = 0x3f;
        if (s->fifo_n == 0) {
            value |= 0x80;
        }
    }

    trace_mpu401_io_read(addr, value);
    return value;
}

static void mpu401_write(void *opaque, hwaddr addr, uint64_t val,
                         unsigned size)
{
    MPU401State *s = opaque;
    uint8_t value = val;

    trace_mpu401_io_write(addr, value);

    if (addr == 0) {
        /* Data port: in UART mode this is the MIDI byte stream. */
        if (s->uart_mode) {
            midiout_send(s->midi, value);
        }
        return;
    }

    /* Command port.  In UART mode only the reset command is honoured. */
    if (s->uart_mode && value != 0xff) {
        return;
    }

    switch (value) {
    case 0xff:                          /* reset */
        if (s->uart_mode) {
            s->uart_mode = false;
            mpu401_clear_fifo(s);
        } else {
            mpu401_clear_fifo(s);
            mpu401_fifo_push(s, MPU401_ACK);
        }
        break;
    case 0x3f:                          /* enter UART mode */
        s->uart_mode = true;
        mpu401_fifo_push(s, MPU401_ACK);
        break;
    case 0xac:                          /* request version */
        mpu401_fifo_push(s, MPU401_ACK);
        mpu401_fifo_push(s, MPU401_VERSION);
        break;
    case 0xad:                          /* request revision */
        mpu401_fifo_push(s, MPU401_ACK);
        mpu401_fifo_push(s, MPU401_REVISION);
        break;
    default:
        if (!s->uart_mode) {
            mpu401_fifo_push(s, MPU401_ACK);
        }
        break;
    }
}

static const MemoryRegionOps mpu401_ops = {
    .read = mpu401_read,
    .write = mpu401_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 1,
        .max_access_size = 1,
    },
    .impl = {
        .min_access_size = 1,
        .max_access_size = 1,
    },
};

static void mpu401_reset(DeviceState *dev)
{
    MPU401State *s = MPU401(dev);

    s->uart_mode = false;
    mpu401_clear_fifo(s);
}

static void mpu401_realize(DeviceState *dev, Error **errp)
{
    MPU401State *s = MPU401(dev);
    ISABus *bus = isa_bus_from_device(ISA_DEVICE(dev));

    if (s->irq_num >= ISA_NUM_IRQS) {
        error_setg(errp, "invalid IRQ %u (max %u)", s->irq_num,
                   ISA_NUM_IRQS - 1);
        return;
    }
    s->pic = isa_bus_get_irq(bus, s->irq_num);

    if (s->output < -1) {
        error_setg(errp, "invalid MIDI output %d", s->output);
        return;
    }

    if (s->output >= 0) {
        s->midi = midiout_open(s->output, errp);
        if (!s->midi) {
            return;
        }
    } else {
        int index = midiout_pick();

        if (index >= 0) {
            s->midi = midiout_open(index, errp);
            if (!s->midi) {
                return;
            }
        }
    }

    memory_region_init_io(&s->ioport, OBJECT(dev), &mpu401_ops, s,
                          "mpu401", 2);
    isa_register_ioport(ISA_DEVICE(dev), &s->ioport, s->iobase);
}

static void mpu401_unrealize(DeviceState *dev)
{
    MPU401State *s = MPU401(dev);

    if (s->midi) {
        midiout_close(s->midi);
        s->midi = NULL;
    }
}

static const Property mpu401_properties[] = {
    DEFINE_PROP_UINT32("iobase", MPU401State, iobase, 0x330),
    /*
     * IRQ 9 is the ACPI SCI on the PIIX4-compatible south bridge used by
     * this machine, so default to the equally common jumper setting 5.
     */
    DEFINE_PROP_UINT32("irq", MPU401State, irq_num, 5),
    DEFINE_PROP_INT32("output", MPU401State, output, -1),
};

static void mpu401_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = mpu401_realize;
    dc->unrealize = mpu401_unrealize;
    device_class_set_legacy_reset(dc, mpu401_reset);
    device_class_set_props(dc, mpu401_properties);
    dc->desc = "Roland MPU-401 MIDI interface";
    set_bit(DEVICE_CATEGORY_SOUND, dc->categories);
}

static const TypeInfo mpu401_info = {
    .name          = TYPE_MPU401,
    .parent        = TYPE_ISA_DEVICE,
    .instance_size = sizeof(MPU401State),
    .class_init    = mpu401_class_init,
};

static void mpu401_register_types(void)
{
    type_register_static(&mpu401_info);
}

type_init(mpu401_register_types);
