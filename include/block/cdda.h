/*
 * CD-DA (audio CD) disc image helper
 *
 * Parses CUE/BIN and Alcohol MDS/MDF images and exposes their track layout
 * so that the ATAPI layer can implement the CD audio command set.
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

#ifndef BLOCK_CDDA_H
#define BLOCK_CDDA_H

#include "qemu/typedefs.h"
#include <stdbool.h>
#include <stdint.h>

/* One track of a CD-DA image, as seen by the guest. */
typedef struct CDDATrackInfo {
    int number;         /* track number, 1..99 */
    bool audio;         /* audio track (no logical 2048-byte payload) */
    uint8_t adr_ctl;    /* sub-channel ADR/CTL byte (CTL bit 2 = data) */
    uint8_t mode;       /* 0 = audio, 1 = mode 1, 2 = mode 2 */
    int sector_size;    /* bytes stored per sector in the data file */
    int64_t start_lba;  /* guest LBA of INDEX 01 */
    int64_t pregap;     /* frames of pregap preceding start_lba */
    int64_t length;     /* frames of track data after start_lba */
} CDDATrackInfo;

/* Return the cdda node in a backing chain, or NULL if there is none. */
BlockDriverState *cdda_find_node(BlockDriverState *bs);

/* Non-zero if bs is a cdda node. */
bool cdda_is_cdda(BlockDriverState *bs);

/* Number of tracks, or -1 if bs is not a cdda node. */
int cdda_get_track_count(BlockDriverState *bs);

/* Track description, or NULL. */
const CDDATrackInfo *cdda_get_track(BlockDriverState *bs, int index);

/* Length of the addressable program area in frames. */
int64_t cdda_total_lba(BlockDriverState *bs);

/*
 * Map a guest LBA to a track.  Returns the 0-based track index, or -1.
 * *track_no and *index_no receive the sub-channel track/index values.
 */
int cdda_lookup(BlockDriverState *bs, int64_t lba, int *track_no, int *index_no);

/*
 * Read one raw 2352-byte sector at guest LBA @lba.  Audio is returned as
 * stored; data tracks are returned in raw form with sync/header (EDC/ECC are
 * synthesised as zeroes when the image only stores 2048-byte sectors).
 * *audio is set to whether the sector belongs to an audio track.
 * Returns 0 on success, a negative errno otherwise.
 */
int cdda_read_raw(BlockDriverState *bs, int64_t lba, uint8_t *buf, bool *audio);

#endif /* BLOCK_CDDA_H */
