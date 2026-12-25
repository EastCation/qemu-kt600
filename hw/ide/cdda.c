/*
 * ATAPI CD-DA playback engine
 *
 * Real CD audio is played by the drive itself and comes out of the front
 * panel / analog header, not through the guest sound card.  This file feeds
 * raw 2352-byte audio sectors from a cdda image to a dedicated host audio
 * voice, independent of the AC'97 codec.
 *
 * This is part of a personal, non-upstreamed QEMU fork.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/audio.h"
#include "qemu/error-report.h"
#include "qemu/host-utils.h"
#include "qemu/timer.h"
#include "qemu/thread.h"
#include "qemu/units.h"
#include "system/block-backend.h"
#include "block/cdda.h"
#include "ide-internal.h"

#define CDDA_BYTES_PER_SECTOR 2352
#define CDDA_SAMPLE_RATE      44100
#define CDDA_CHANNELS         2
#define CDDA_BYTES_PER_SEC    (CDDA_SAMPLE_RATE * CDDA_CHANNELS * 2)

/*
 * 28 raw sectors (about 0.37 s) give the refill timer plenty of slack without
 * making a seek flush expensive.  The size is a multiple of the sector size
 * and of the 4-byte sample frame, so ring wraparound never splits a sample.
 */
#define CDDA_RING_SECTORS     28
#define CDDA_RING_SIZE        (CDDA_RING_SECTORS * CDDA_BYTES_PER_SECTOR)
#define CDDA_TICK_NS          (10 * 1000 * 1000)

BlockDriverState *ide_cdda_node(IDEState *s)
{
    if (!s->blk) {
        return NULL;
    }
    return cdda_find_node(blk_bs(s->blk));
}

static void ide_cdda_audio_cb(void *opaque, int avail);

static int64_t ide_cdda_range_bytes(IDEState *s)
{
    return (s->cdda_end_lba - s->cdda_start_lba) * CDDA_BYTES_PER_SECTOR;
}

static size_t ide_cdda_ring_contig(IDEState *s)
{
    return MIN(s->cdda_ring_size - s->cdda_ring_rpos, s->cdda_ring_len);
}

/* Called with cdda_lock held; only the main loop appends. */
static void ide_cdda_ring_append(IDEState *s, const uint8_t *buf, size_t len)
{
    size_t first = MIN(len, s->cdda_ring_size - s->cdda_ring_wpos);

    memcpy(s->cdda_ring + s->cdda_ring_wpos, buf, first);
    if (len > first) {
        memcpy(s->cdda_ring, buf + first, len - first);
    }
    s->cdda_ring_wpos = (s->cdda_ring_wpos + len) % s->cdda_ring_size;
    s->cdda_ring_len += len;
}

static bool ide_cdda_open_voice(IDEState *s)
{
    struct audsettings as = {
        .freq = CDDA_SAMPLE_RATE,
        .nchannels = CDDA_CHANNELS,
        .fmt = AUDIO_FORMAT_S16,
        .big_endian = false,
    };
    Error *err = NULL;

    if (s->cdda_voice) {
        return true;
    }
    if (!s->cdda_audio_be && !audio_be_check(&s->cdda_audio_be, &err)) {
        error_free(err);
        return false;
    }
    s->cdda_voice = audio_be_open_out(s->cdda_audio_be, NULL, "cdda", s,
                                      ide_cdda_audio_cb, &as);
    if (!s->cdda_voice) {
        return false;
    }
    audio_be_set_active_out(s->cdda_audio_be, s->cdda_voice, false);
    return true;
}

/*
 * Fill the ring with raw sectors.  Audio sectors are passed through, anything
 * that is not audio (data track or virtual pregap crossed by a play range) is
 * muted, like a real drive would do.  The file read itself is done without the
 * lock so that the audio callback never waits for the host disk.
 */
static void ide_cdda_fill(IDEState *s)
{
    BlockDriverState *bs = ide_cdda_node(s);

    for (;;) {
        int64_t lba;
        bool audio = false;

        qemu_mutex_lock(&s->cdda_lock);
        if (s->cdda_state != 1 || s->cdda_stream_end ||
            s->cdda_ring_len + CDDA_BYTES_PER_SECTOR > s->cdda_ring_size) {
            qemu_mutex_unlock(&s->cdda_lock);
            break;
        }
        lba = s->cdda_next_lba;
        if (lba >= s->cdda_end_lba) {
            s->cdda_stream_end = true;
            qemu_mutex_unlock(&s->cdda_lock);
            break;
        }
        qemu_mutex_unlock(&s->cdda_lock);

        memset(s->cdda_scratch, 0, CDDA_BYTES_PER_SECTOR);
        if (bs && (cdda_read_raw(bs, lba, s->cdda_scratch, &audio) < 0 ||
                   !audio)) {
            memset(s->cdda_scratch, 0, CDDA_BYTES_PER_SECTOR);
        }

        qemu_mutex_lock(&s->cdda_lock);
        ide_cdda_ring_append(s, s->cdda_scratch, CDDA_BYTES_PER_SECTOR);
        s->cdda_next_lba = lba + 1;
        qemu_mutex_unlock(&s->cdda_lock);
    }
}

static void ide_cdda_audio_cb(void *opaque, int avail)
{
    IDEState *s = opaque;

    qemu_mutex_lock(&s->cdda_lock);
    if (s->cdda_state != 1) {
        goto out;
    }
    while (avail > 0 && s->cdda_ring_len > 0) {
        size_t len = MIN((size_t)avail, ide_cdda_ring_contig(s));
        size_t written;

        written = audio_be_write(s->cdda_audio_be, s->cdda_voice,
                                 s->cdda_ring + s->cdda_ring_rpos, len);
        if (!written) {
            break;
        }
        s->cdda_ring_rpos = (s->cdda_ring_rpos + written) % s->cdda_ring_size;
        s->cdda_ring_len -= written;
        s->cdda_played += written;
        avail -= written;
    }
    if (s->cdda_played >= ide_cdda_range_bytes(s) && !s->cdda_ring_len) {
        s->cdda_state = 0;
    }
out:
    qemu_mutex_unlock(&s->cdda_lock);
}

static void ide_cdda_timer_cb(void *opaque)
{
    IDEState *s = opaque;
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    int64_t range;
    bool playing, deactivate = false;

    ide_cdda_fill(s);

    qemu_mutex_lock(&s->cdda_lock);
    range = ide_cdda_range_bytes(s);
    if (s->cdda_state == 1) {
        if (!s->cdda_voice) {
            int64_t delta = now - s->cdda_last_tick;
            int64_t bytes;

            if (delta < 0) {
                delta = 0;
            }
            bytes = muldiv64(delta, CDDA_BYTES_PER_SEC,
                             NANOSECONDS_PER_SECOND);
            bytes = MIN(bytes, (int64_t)s->cdda_ring_len);
            s->cdda_ring_rpos = (s->cdda_ring_rpos + bytes) % s->cdda_ring_size;
            s->cdda_ring_len -= bytes;
            s->cdda_played += bytes;
        }
        s->cdda_last_tick = now;
        if (s->cdda_played >= range && !s->cdda_ring_len) {
            s->cdda_played = range;
            s->cdda_state = 0;
        }
    }
    playing = s->cdda_state == 1;
    /*
     * Playback can end inside the audio callback, which must not call back
     * into the backend.  Deactivate the voice from here instead.
     */
    deactivate = !playing && s->cdda_voice;
    qemu_mutex_unlock(&s->cdda_lock);

    if (deactivate) {
        audio_be_set_active_out(s->cdda_audio_be, s->cdda_voice, false);
    }
    if (playing) {
        timer_mod(s->cdda_timer, now + CDDA_TICK_NS);
    }
}

void ide_cdda_init(IDEState *s)
{
    qemu_mutex_init(&s->cdda_lock);
    s->cdda_ring = g_malloc(CDDA_RING_SIZE);
    s->cdda_scratch = g_malloc(CDDA_BYTES_PER_SECTOR);
    s->cdda_ring_size = CDDA_RING_SIZE;
    s->cdda_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, ide_cdda_timer_cb, s);
    s->cdda_state = 0;
}

void ide_cdda_reset(IDEState *s)
{
    SWVoiceOut *voice;
    AudioBackend *be;

    if (!s->cdda_timer) {
        return;
    }

    timer_del(s->cdda_timer);

    qemu_mutex_lock(&s->cdda_lock);
    s->cdda_state = 0;
    s->cdda_ring_rpos = s->cdda_ring_wpos = s->cdda_ring_len = 0;
    s->cdda_start_lba = 0;
    s->cdda_end_lba = 0;
    s->cdda_next_lba = 0;
    s->cdda_played = 0;
    s->cdda_last_tick = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->cdda_stream_end = false;
    s->cdda_raw = false;
    voice = s->cdda_voice;
    be = s->cdda_audio_be;
    qemu_mutex_unlock(&s->cdda_lock);

    if (voice) {
        audio_be_set_active_out(be, voice, false);
    }
}

void ide_cdda_stop(IDEState *s)
{
    SWVoiceOut *voice;
    AudioBackend *be;

    if (!s->cdda_timer) {
        return;
    }

    qemu_mutex_lock(&s->cdda_lock);
    s->cdda_state = 0;
    voice = s->cdda_voice;
    be = s->cdda_audio_be;
    qemu_mutex_unlock(&s->cdda_lock);

    if (voice) {
        audio_be_set_active_out(be, voice, false);
    }
}

bool ide_cdda_play(IDEState *s, int64_t start_lba, int64_t end_lba)
{
    int64_t now;

    if (!s->cdda_timer || start_lba < 0 || end_lba <= start_lba) {
        return false;
    }

    if (s->cdda_voice) {
        audio_be_set_active_out(s->cdda_audio_be, s->cdda_voice, false);
    }

    qemu_mutex_lock(&s->cdda_lock);
    s->cdda_start_lba = start_lba;
    s->cdda_end_lba = end_lba;
    s->cdda_next_lba = start_lba;
    s->cdda_played = 0;
    s->cdda_ring_rpos = s->cdda_ring_wpos = s->cdda_ring_len = 0;
    s->cdda_stream_end = false;
    s->cdda_state = 1;
    now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->cdda_last_tick = now;
    qemu_mutex_unlock(&s->cdda_lock);

    ide_cdda_open_voice(s);
    ide_cdda_fill(s);

    if (s->cdda_voice) {
        audio_be_set_active_out(s->cdda_audio_be, s->cdda_voice, true);
    }
    timer_mod(s->cdda_timer, now + CDDA_TICK_NS);
    return true;
}

void ide_cdda_pause(IDEState *s, bool resume)
{
    SWVoiceOut *voice;
    AudioBackend *be;
    int64_t now = 0;
    bool changed = false;

    if (!s->cdda_timer) {
        return;
    }

    qemu_mutex_lock(&s->cdda_lock);
    if (s->cdda_state == 1 || s->cdda_state == 2) {
        s->cdda_state = resume ? 1 : 2;
        now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        s->cdda_last_tick = now;
        changed = true;
    }
    voice = s->cdda_voice;
    be = s->cdda_audio_be;
    qemu_mutex_unlock(&s->cdda_lock);

    if (!changed) {
        return;
    }
    if (voice) {
        audio_be_set_active_out(be, voice, resume);
    }
    if (resume) {
        /* the voice is optional: without one the virtual clock paces playback */
        timer_mod(s->cdda_timer, now + CDDA_TICK_NS);
    }
}

void ide_cdda_seek(IDEState *s, int64_t lba)
{
    if (!s->cdda_timer) {
        return;
    }

    qemu_mutex_lock(&s->cdda_lock);
    if (s->cdda_state == 0) {
        s->cdda_start_lba = lba;
        s->cdda_end_lba = lba;
        s->cdda_next_lba = lba;
        s->cdda_played = 0;
        s->cdda_ring_rpos = s->cdda_ring_wpos = s->cdda_ring_len = 0;
        s->cdda_stream_end = true;
    }
    qemu_mutex_unlock(&s->cdda_lock);
}

void ide_cdda_status(IDEState *s, IDECDDAStatus *st)
{
    BlockDriverState *bs = ide_cdda_node(s);
    int64_t lba, total;

    memset(st, 0, sizeof(*st));
    st->state = 0;
    st->track = 1;
    st->index = 1;
    st->adr_ctl = 0x14;

    if (!s->cdda_timer) {
        return;
    }

    qemu_mutex_lock(&s->cdda_lock);
    st->state = s->cdda_state;
    lba = s->cdda_start_lba + s->cdda_played / CDDA_BYTES_PER_SECTOR;
    qemu_mutex_unlock(&s->cdda_lock);

    if (!bs) {
        st->lba = lba;
        return;
    }

    total = cdda_total_lba(bs);
    st->has_audio = false;
    for (int i = 0; i < cdda_get_track_count(bs); i++) {
        const CDDATrackInfo *t = cdda_get_track(bs, i);

        if (t && t->audio) {
            st->has_audio = true;
            break;
        }
    }

    if (lba >= total && total > 0) {
        lba = total - 1;
    }
    if (lba < 0) {
        lba = 0;
    }
    st->lba = lba;

    {
        int idx = cdda_lookup(bs, lba, &st->track, &st->index);
        const CDDATrackInfo *t = idx >= 0 ? cdda_get_track(bs, idx) : NULL;

        if (!t && total > 0) {
            t = cdda_get_track(bs, cdda_get_track_count(bs) - 1);
        }
        if (t) {
            st->track = t->number;
            st->audio = t->audio;
            st->adr_ctl = t->adr_ctl;
            st->track_start = t->start_lba;
            if (idx < 0) {
                st->index = 1;
            }
        }
    }
}

int ide_cdda_read_raw(IDEState *s, int64_t lba, uint8_t *buf, bool *audio)
{
    BlockDriverState *bs = ide_cdda_node(s);

    if (!bs) {
        return -ENOENT;
    }
    return cdda_read_raw(bs, lba, buf, audio);
}
