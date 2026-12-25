/*
 * Host MIDI output support for the MPU-401 device.
 *
 * On Windows this enumerates and drives the WinMM MIDI output devices.
 * On other hosts the stub reports no devices; the MPU-401 itself still
 * works for the guest, it just discards its MIDI stream.
 *
 * This file is part of the MoeRain C-KT600L personal fork and must not
 * be submitted to QEMU upstream.  See NOTICE.md.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include "qemu/thread.h"
#include "hw/audio/midiout.h"
#include "trace.h"

#ifdef _WIN32
#include <io.h>
#include <mmsystem.h>

/* Bytes of a SysEx message we are willing to buffer. */
#define MIDIOUT_MAX_SYSEX (64 * 1024)

struct MidiOut {
    HMIDIOUT handle;
    QemuMutex lock;
    GPtrArray *pending;         /* in-flight MIDIHDR * for SysEx */
    GByteArray *sysex;          /* SysEx being assembled */
    uint8_t running;            /* running status, 0 if none */
    uint8_t data[2];
    int have;
    int need;
    bool in_sysex;
};

static void midiout_send_short(MidiOut *s, DWORD msg)
{
    MMRESULT ret;

    ret = midiOutShortMsg(s->handle, msg);

    if (ret == MMSYSERR_NOERROR) {
        trace_midiout_short(msg);
    } else {
        trace_midiout_error((int)ret, msg);
    }
}

static void CALLBACK midiout_winmm_cb(HMIDIOUT handle, UINT msg,
                                      DWORD_PTR inst, DWORD_PTR param1,
                                      DWORD_PTR param2)
{
    MidiOut *s = (MidiOut *)inst;
    MIDIHDR *hdr = (MIDIHDR *)param1;

    if (msg != MOM_DONE || !s || !hdr) {
        return;
    }

    qemu_mutex_lock(&s->lock);
    g_ptr_array_remove(s->pending, hdr);
    midiOutUnprepareHeader(s->handle, hdr, sizeof(*hdr));
    qemu_mutex_unlock(&s->lock);

    g_free(hdr->lpData);
    g_free(hdr);
}

static void midiout_flush_sysex(MidiOut *s)
{
    MIDIHDR *hdr;
    MMRESULT ret;

    if (s->sysex->len == 0) {
        return;
    }
    if (s->sysex->len > MIDIOUT_MAX_SYSEX) {
        trace_midiout_sysex_drop(s->sysex->len);
        g_byte_array_set_size(s->sysex, 0);
        return;
    }

    hdr = g_new0(MIDIHDR, 1);
    hdr->lpData = (LPSTR)g_memdup2(s->sysex->data, s->sysex->len);
    hdr->dwBufferLength = s->sysex->len;

    ret = midiOutPrepareHeader(s->handle, hdr, sizeof(*hdr));
    if (ret != MMSYSERR_NOERROR) {
        trace_midiout_error((int)ret, 0);
        g_free(hdr->lpData);
        g_free(hdr);
        g_byte_array_set_size(s->sysex, 0);
        return;
    }

    qemu_mutex_lock(&s->lock);
    g_ptr_array_add(s->pending, hdr);
    qemu_mutex_unlock(&s->lock);

    trace_midiout_sysex(s->sysex->len);
    ret = midiOutLongMsg(s->handle, hdr, sizeof(*hdr));
    if (ret != MMSYSERR_NOERROR) {
        trace_midiout_error((int)ret, 0);
        qemu_mutex_lock(&s->lock);
        g_ptr_array_remove(s->pending, hdr);
        qemu_mutex_unlock(&s->lock);
        midiOutUnprepareHeader(s->handle, hdr, sizeof(*hdr));
        g_free(hdr->lpData);
        g_free(hdr);
    }

    g_byte_array_set_size(s->sysex, 0);
}

int midiout_count(void)
{
    return (int)midiOutGetNumDevs();
}

char *midiout_get_name(int index)
{
    MIDIOUTCAPSW caps;
    MMRESULT ret;
    wchar_t wname[MAXPNAMELEN];
    int len;

    if (index < 0 || index >= midiout_count()) {
        return NULL;
    }

    memset(&caps, 0, sizeof(caps));
    ret = midiOutGetDevCapsW((UINT_PTR)index, &caps, sizeof(caps));
    if (ret != MMSYSERR_NOERROR) {
        return NULL;
    }

    memcpy(wname, caps.szPname, sizeof(wname));
    wname[ARRAY_SIZE(wname) - 1] = 0;
    len = WideCharToMultiByte(CP_UTF8, 0, wname, -1, NULL, 0, NULL, NULL);
    if (len <= 0) {
        return g_strdup("(unknown)");
    }

    {
        char *name = g_malloc(len);
        WideCharToMultiByte(CP_UTF8, 0, wname, -1, name, len, NULL, NULL);
        return name;
    }
}

MidiOut *midiout_open(int index, Error **errp)
{
    MidiOut *s;
    MMRESULT ret;
    g_autofree char *name = NULL;

    if (index < 0 || index >= midiout_count()) {
        error_setg(errp, "invalid MIDI output %d (host has %d device(s))",
                   index, midiout_count());
        return NULL;
    }

    s = g_new0(MidiOut, 1);
    qemu_mutex_init(&s->lock);
    s->pending = g_ptr_array_new();
    s->sysex = g_byte_array_new();

    ret = midiOutOpen(&s->handle, (UINT)index,
                      (DWORD_PTR)midiout_winmm_cb, (DWORD_PTR)s,
                      CALLBACK_FUNCTION);
    if (ret != MMSYSERR_NOERROR) {
        name = midiout_get_name(index);
        error_setg(errp, "cannot open MIDI output %d '%s' (WinMM error %u)",
                   index, name ? name : "?", (unsigned)ret);
        g_byte_array_unref(s->sysex);
        g_ptr_array_unref(s->pending);
        qemu_mutex_destroy(&s->lock);
        g_free(s);
        return NULL;
    }

    midiOutReset(s->handle);
    name = midiout_get_name(index);
    info_report("mpu401: using host MIDI output %d: %s", index,
                name ? name : "?");
    return s;
}

void midiout_send(MidiOut *s, uint8_t byte)
{
    if (!s) {
        return;
    }

    trace_midiout_byte(byte);

    /* Real-time messages may appear anywhere and go out immediately. */
    if (byte >= 0xf8) {
        midiout_send_short(s, byte);
        return;
    }

    if (s->in_sysex) {
        g_byte_array_append(s->sysex, &byte, 1);
        if (byte == 0xf7) {
            s->in_sysex = false;
            s->running = 0;
            midiout_flush_sysex(s);
        }
        return;
    }

    if (byte & 0x80) {
        s->running = byte;
        s->have = 0;

        switch (byte & 0xf0) {
        case 0x80:
        case 0x90:
        case 0xa0:
        case 0xb0:
        case 0xe0:
            s->need = 2;
            return;
        case 0xc0:
        case 0xd0:
            s->need = 1;
            return;
        default:
            break;
        }

        switch (byte) {
        case 0xf0:                      /* SysEx start */
            s->in_sysex = true;
            g_byte_array_set_size(s->sysex, 0);
            g_byte_array_append(s->sysex, &byte, 1);
            s->need = 0;
            return;
        case 0xf1:                      /* MTC quarter frame */
        case 0xf3:                      /* song select */
            s->need = 1;
            return;
        case 0xf2:                      /* song position */
            s->need = 2;
            return;
        case 0xf6:                      /* tune request */
        case 0xf7:                      /* EOX outside SysEx */
            midiout_send_short(s, byte);
            break;
        default:
            break;
        }
        s->running = 0;
        s->need = 0;
        return;
    }

    if (!s->running || s->need == 0 || s->have >= s->need) {
        return;
    }

    s->data[s->have++] = byte;
    if (s->have == s->need) {
        DWORD msg = s->running | ((DWORD)s->data[0] << 8);
        if (s->need == 2) {
            msg |= (DWORD)s->data[1] << 16;
        }
        midiout_send_short(s, msg);
        s->have = 0;
        if (s->running >= 0xf0) {
            s->running = 0;
        }
    }
}

void midiout_close(MidiOut *s)
{
    bool idle;

    if (!s) {
        return;
    }

    midiOutReset(s->handle);

    /* Give WinMM a moment to complete queued SysEx buffers. */
    for (int i = 0; i < 200; i++) {
        qemu_mutex_lock(&s->lock);
        idle = s->pending->len == 0;
        qemu_mutex_unlock(&s->lock);
        if (idle) {
            break;
        }
        g_usleep(10000);
    }

    midiOutClose(s->handle);

    qemu_mutex_lock(&s->lock);
    idle = s->pending->len == 0;
    qemu_mutex_unlock(&s->lock);

    if (!idle) {
        /*
         * A MOM_DONE callback still references @s.  Leaking this small
         * structure at shutdown is safer than a use-after-free.
         */
        return;
    }

    g_byte_array_unref(s->sysex);
    g_ptr_array_unref(s->pending);
    qemu_mutex_destroy(&s->lock);
    g_free(s);
}

#else /* !_WIN32 */

struct MidiOut {
    int unused;
};

int midiout_count(void)
{
    return 0;
}

char *midiout_get_name(int index)
{
    (void)index;
    return NULL;
}

MidiOut *midiout_open(int index, Error **errp)
{
    (void)index;
    error_setg(errp, "host MIDI output is not supported on this platform");
    return NULL;
}

void midiout_send(MidiOut *s, uint8_t byte)
{
    (void)s;
    (void)byte;
}

void midiout_close(MidiOut *s)
{
    (void)s;
}

#endif /* _WIN32 */

static int midiout_selected = -1;
static bool midiout_pick_done;

static int midiout_read_byte(void)
{
#ifdef _WIN32
    unsigned char c;

    if (_read(_fileno(stdin), &c, 1) != 1) {
        return EOF;
    }
    return c;
#else
    unsigned char c;

    if (read(STDIN_FILENO, &c, 1) != 1) {
        return EOF;
    }
    return c;
#endif
}

static int midiout_read_number(void)
{
    char line[32];
    int len = 0;
    int c;

    for (;;) {
        c = midiout_read_byte();
        if (c == EOF) {
            return -1;
        }
        if (c == '\r' || c == '\n') {
            if (len == 0) {
                continue;
            }
            break;
        }
        if ((c == '\b' || c == 0x7f) && len > 0) {
            len--;
            continue;
        }
        if (c >= '0' && c <= '9' && len < (int)sizeof(line) - 1) {
            line[len++] = c;
        }
    }

    line[len] = '\0';
    return atoi(line);
}

int midiout_pick(void)
{
    int count, index;

    if (midiout_pick_done) {
        return midiout_selected;
    }
    midiout_pick_done = true;

    count = midiout_count();
    if (count <= 0) {
        warn_report("mpu401: no host MIDI output devices found; "
                    "MIDI output disabled");
        midiout_selected = -1;
        return -1;
    }

#ifdef _WIN32
    if (!getenv("QEMU_MPU401_PROMPT") && !_isatty(_fileno(stdin)))
#else
    if (!getenv("QEMU_MPU401_PROMPT") && !isatty(STDIN_FILENO))
#endif
    {
        index = 0;
        info_report("mpu401: no console for MIDI output selection, "
                    "using device 0");
    } else {
        fprintf(stderr, "======Please choose a mpu401 output=====\n");
        for (int i = 0; i < count; i++) {
            g_autofree char *name = midiout_get_name(i);
            fprintf(stderr, "[%d] %s\n", i, name ? name : "(unknown)");
        }
        fprintf(stderr, "========================================\n");

        for (;;) {
            fprintf(stderr, "\nenter a number: ");
            fflush(stderr);
            index = midiout_read_number();
            if (index >= 0 && index < count) {
                break;
            }
            if (index < 0) {
                fprintf(stderr, "\n");
                midiout_selected = -1;
                return -1;
            }
            fprintf(stderr, "invalid choice, expected 0..%d\n", count - 1);
        }
    }

    midiout_selected = index;
    return index;
}
