/*
 * Host MIDI output support for the MPU-401 emulation.
 *
 * Windows uses the WinMM MIDI output API, which exposes exactly the
 * devices the user sees in the "MIDI output" selection of other
 * applications (Microsoft GS Wavetable Synth, VirtualMIDISynth, ...).
 * The index accepted here is the WinMM device number.
 *
 * This file is part of the MoeRain C-KT600L personal fork and must not
 * be submitted to QEMU upstream.  See NOTICE.md.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_AUDIO_MIDIOUT_H
#define HW_AUDIO_MIDIOUT_H

#include "qapi/error.h"

typedef struct MidiOut MidiOut;

/* Number of host MIDI output devices, 0 if unsupported/none. */
int midiout_count(void);

/* Name of device @index (UTF-8), or NULL.  Free with g_free(). */
char *midiout_get_name(int index);

/*
 * Ask the user which output to use when the mpu401 "output" property was
 * not given.  Prints the list on the console and reads a number from
 * stdin.  Returns -1 when no device is available.  The answer is cached,
 * so additional mpu401 devices reuse the same selection.
 */
int midiout_pick(void);

/* Open host device @index, or return NULL and set @errp. */
MidiOut *midiout_open(int index, Error **errp);

/* Feed one MIDI byte (running status and SysEx are handled internally). */
void midiout_send(MidiOut *s, uint8_t byte);

void midiout_close(MidiOut *s);

#endif /* HW_AUDIO_MIDIOUT_H */
