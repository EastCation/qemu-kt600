/*
 * CD-DA (audio CD) disc image format driver
 *
 * A read-only block format driver wrapping CUE/BIN and Alcohol MDS/MDF
 * images.  The whole disc is presented as 2048-byte logical sectors so that
 * the normal ATAPI data path keeps working for data tracks; audio tracks (and
 * virtual pregaps) read back as zeroes.  The real track table and raw
 * 2352-byte sectors are exposed through include/block/cdda.h for the CD audio
 * command set.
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
#include "qemu/bswap.h"
#include "qemu/error-report.h"
#include "qemu/module.h"
#include "qemu/thread.h"
#include "block/block_int.h"
#include "block/block-io.h"
#include "block/cdda.h"
#include "qapi/error.h"

#define CDDA_MAX_SHEET_SIZE (64 * 1024 * 1024)

typedef struct CDDATrackInternal {
    CDDATrackInfo info;
    int file;
    int64_t file_offset;    /* byte offset of INDEX 01 in the data file */
    bool pregap_in_file;    /* pregap bytes are present in the data file */
    int mode;               /* 1 or 2 for data tracks */
} CDDATrackInternal;

typedef struct BDRVCDDAState {
    CDDATrackInternal *tracks;
    int ntracks;
    int64_t total_lba;
    int *fds;
    char **names;
    int nfiles;
    QemuMutex lock;
} BDRVCDDAState;

/* ------------------------------------------------------------------ */
/* Parsing helpers                                                    */

typedef struct ParseFile {
    char *name;
} ParseFile;

typedef struct ParseTrack {
    int number;
    int file;
    int64_t index0;     /* CUE: INDEX 00 frame; MDS: pregap frames */
    int64_t index1;     /* CUE: INDEX 01 frame; MDS: track length frames */
    int64_t abs_start;  /* MDS: absolute frame of the start of the pregap */
    int64_t file_offset;/* byte offset of track data */
    int64_t length;     /* track length in frames, excluding the pregap */
    bool audio;
    int sector_size;
    int data_off;       /* offset of the 2048-byte payload in a raw sector */
    int mode;
    uint8_t adr_ctl;
} ParseTrack;

typedef struct ParseCtx {
    ParseFile *files;
    int nfiles;
    ParseTrack *tracks;
    int ntracks;
} ParseCtx;

static void parse_ctx_destroy(ParseCtx *pc)
{
    int i;

    for (i = 0; i < pc->nfiles; i++) {
        g_free(pc->files[i].name);
    }
    g_free(pc->files);
    g_free(pc->tracks);
    memset(pc, 0, sizeof(*pc));
}

static int parse_add_file(ParseCtx *pc, const char *name)
{
    int i;

    for (i = 0; i < pc->nfiles; i++) {
        if (!strcmp(pc->files[i].name, name)) {
            return i;
        }
    }
    pc->files = g_renew(ParseFile, pc->files, pc->nfiles + 1);
    pc->files[pc->nfiles].name = g_strdup(name);
    return pc->nfiles++;
}

static ParseTrack *parse_add_track(ParseCtx *pc)
{
    ParseTrack *t;

    pc->tracks = g_renew(ParseTrack, pc->tracks, pc->ntracks + 1);
    t = &pc->tracks[pc->ntracks++];
    memset(t, 0, sizeof(*t));
    t->number = pc->ntracks;
    t->file = -1;
    t->index0 = -1;
    t->index1 = -1;
    t->sector_size = 2352;
    return t;
}

/*
 * Split a CUE line into whitespace separated tokens.  Double quotes group
 * tokens and are removed.  Returns NULL when the line is exhausted.
 */
static char *cue_token(char **pp)
{
    char *p = *pp;
    char *start;

    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (!*p || *p == '\r' || *p == '\n') {
        *pp = p;
        return NULL;
    }
    if (*p == '"') {
        p++;
        start = p;
        while (*p && *p != '"') {
            p++;
        }
        if (*p == '"') {
            *p++ = '\0';
        }
        *pp = p;
        return start;
    }
    start = p;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        p++;
    }
    if (*p) {
        *p++ = '\0';
    }
    *pp = p;
    return start;
}

static int cue_parse_msf(const char *s, int64_t *out)
{
    unsigned int m, sec, f;
    uint64_t frames;
    char extra;

    if (sscanf(s, "%u:%u:%u%c", &m, &sec, &f, &extra) == 3) {
        *out = (int64_t)m * 60 * 75 + (int64_t)sec * 75 + f;
        return 0;
    }
    if (sscanf(s, "%" SCNu64 "%c", &frames, &extra) == 1) {
        *out = frames;
        return 0;
    }
    return -EINVAL;
}

static int cue_track_type(const char *type, ParseTrack *t)
{
    if (!g_ascii_strcasecmp(type, "AUDIO")) {
        t->audio = true;
        t->sector_size = 2352;
        t->data_off = 0;
        t->mode = 0;
        t->adr_ctl = 0x10;
        return 0;
    }
    t->audio = false;
    t->adr_ctl = 0x14;
    if (!g_ascii_strcasecmp(type, "MODE1/2048")) {
        t->sector_size = 2048;
        t->data_off = 0;
        t->mode = 1;
    } else if (!g_ascii_strcasecmp(type, "MODE1/2352")) {
        t->sector_size = 2352;
        t->data_off = 16;
        t->mode = 1;
    } else if (!g_ascii_strcasecmp(type, "MODE2/2336") ||
               !g_ascii_strcasecmp(type, "CDI/2336")) {
        t->sector_size = 2336;
        t->data_off = 8;
        t->mode = 2;
    } else if (!g_ascii_strcasecmp(type, "MODE2/2352") ||
               !g_ascii_strcasecmp(type, "CDI/2352")) {
        t->sector_size = 2352;
        t->data_off = 24;
        t->mode = 2;
    } else {
        return -EINVAL;
    }
    return 0;
}

static int cdda_parse_cue(const char *buf, int64_t len, ParseCtx *pc,
                          Error **errp)
{
    char *copy, *line, *next;
    ParseTrack *cur = NULL;
    int cur_file = -1;
    int ret = 0;

    copy = g_strndup(buf, len);
    line = copy;
    while (line && *line) {
        char *cmd, *p;

        next = strchr(line, '\n');
        if (next) {
            *next++ = '\0';
        }
        p = line;
        cmd = cue_token(&p);
        if (!cmd || cmd[0] == ';' || !g_ascii_strcasecmp(cmd, "REM")) {
            line = next;
            continue;
        }

        if (!g_ascii_strcasecmp(cmd, "FILE")) {
            char *name = cue_token(&p);

            if (!name) {
                error_setg(errp, "cdda: malformed FILE in cue sheet");
                ret = -EINVAL;
                break;
            }
            cur_file = parse_add_file(pc, name);
        } else if (!g_ascii_strcasecmp(cmd, "TRACK")) {
            char *num = cue_token(&p);
            char *type = cue_token(&p);
            long n;

            if (cur_file < 0 || !num || !type) {
                error_setg(errp, "cdda: TRACK without FILE in cue sheet");
                ret = -EINVAL;
                break;
            }
            n = strtol(num, NULL, 10);
            if (n < 1 || n > 99) {
                error_setg(errp, "cdda: invalid track number %ld", n);
                ret = -EINVAL;
                break;
            }
            cur = parse_add_track(pc);
            cur->number = n;
            cur->file = cur_file;
            if (cue_track_type(type, cur) < 0) {
                error_setg(errp, "cdda: unsupported track type '%s'", type);
                ret = -EINVAL;
                break;
            }
        } else if (!g_ascii_strcasecmp(cmd, "INDEX")) {
            char *idx = cue_token(&p);
            char *pos = cue_token(&p);
            int64_t frame;
            long n;

            if (!cur || !idx || !pos) {
                error_setg(errp, "cdda: malformed INDEX in cue sheet");
                ret = -EINVAL;
                break;
            }
            n = strtol(idx, NULL, 10);
            if (cue_parse_msf(pos, &frame) < 0) {
                error_setg(errp, "cdda: invalid INDEX time '%s'", pos);
                ret = -EINVAL;
                break;
            }
            if (n == 0) {
                cur->index0 = frame;
            } else if (n == 1) {
                cur->index1 = frame;
            }
        }
        /* PREGAP, POSTGAP, FLAGS, CATALOG, TITLE, PERFORMER... ignored */

        line = next;
    }
    g_free(copy);

    if (ret == 0 && pc->ntracks == 0) {
        error_setg(errp, "cdda: cue sheet contains no tracks");
        ret = -EINVAL;
    }
    return ret;
}

/* ------------------------------------------------------------------ */
/* MDS parsing                                                        */

static int mds_track_mode(uint8_t mode, ParseTrack *t)
{
    switch (mode & 0x0f) {
    case 0x00:
    case 0x03:
    case 0x07:
        t->audio = false;
        t->mode = 2;
        break;
    case 0x01:
    case 0x09:
        t->audio = true;
        t->mode = 0;
        break;
    case 0x02:
    case 0x0a:
        t->audio = false;
        t->mode = 1;
        break;
    case 0x04:
    case 0x05:
    case 0x0c:
    case 0x0d:
        t->audio = false;
        t->mode = 2;
        break;
    default:
        return -EINVAL;
    }
    return 0;
}

static char *mds_track_filename(const uint8_t *data, int64_t len,
                                uint32_t footer_offset, const char *mds_name)
{
    uint32_t name_off;
    uint32_t wide;
    char *name = NULL;

    if (footer_offset == 0 || (int64_t)footer_offset + 16 > len) {
        goto fallback;
    }
    name_off = ldl_le_p(data + footer_offset);
    wide = ldl_le_p(data + footer_offset + 4);
    if (name_off == 0 || (int64_t)name_off >= len) {
        goto fallback;
    }
    if (wide) {
        name = g_utf16_to_utf8((const gunichar2 *)(data + name_off), -1,
                               NULL, NULL, NULL);
    } else {
        name = g_strndup((const char *)(data + name_off), len - name_off);
    }
    if (!name || !name[0]) {
        g_free(name);
        goto fallback;
    }
    return name;

fallback:
    if (mds_name) {
        const char *dot = strrchr(mds_name, '.');

        if (dot) {
            return g_strdup_printf("%.*s.mdf", (int)(dot - mds_name), mds_name);
        }
    }
    return g_strdup("*.mdf");
}

static int cdda_parse_mds(const uint8_t *data, int64_t len,
                          const char *mds_name, ParseCtx *pc, Error **errp)
{
    uint32_t sessions_off;
    uint16_t nsessions;
    int i, j, ret = 0;

    if (len < 88 || memcmp(data, "MEDIA DESCRIPTOR", 16)) {
        error_setg(errp, "cdda: not an MDS image");
        return -EINVAL;
    }
    nsessions = lduw_le_p(data + 20);
    sessions_off = ldl_le_p(data + 80);
    if (nsessions == 0 || sessions_off == 0 ||
        (int64_t)sessions_off + (int64_t)nsessions * 24 > len) {
        error_setg(errp, "cdda: invalid MDS session table");
        return -EINVAL;
    }

    for (i = 0; i < nsessions; i++) {
        const uint8_t *sb = data + sessions_off + i * 24;
        int64_t cursor = (int32_t)ldl_le_p(sb);
        uint8_t nblocks = sb[10];
        uint32_t tracks_off = ldl_le_p(sb + 20);

        if (tracks_off == 0 ||
            (int64_t)tracks_off + (int64_t)nblocks * 80 > len) {
            error_setg(errp, "cdda: invalid MDS track table");
            return -EINVAL;
        }

        for (j = 0; j < nblocks; j++) {
            const uint8_t *tb = data + tracks_off + j * 80;
            uint8_t mode = tb[0];
            uint8_t subchannel = tb[1];
            uint8_t point = tb[4];
            uint32_t extra_off = ldl_le_p(tb + 12);
            uint16_t sector_size = lduw_le_p(tb + 16);
            uint64_t start_offset = ldq_le_p(tb + 40);
            uint32_t footer_off = ldl_le_p(tb + 52);
            uint32_t pregap = 0;
            uint32_t length = 0;
            char *fname;
            ParseTrack *t;

            if (point >= 0xa0) {
                continue;   /* A0/A1/A2 pseudo tracks */
            }
            if (extra_off && (int64_t)extra_off + 8 <= len) {
                pregap = ldl_le_p(data + extra_off);
                length = ldl_le_p(data + extra_off + 4);
            }
            if (sector_size == 0) {
                continue;
            }
            if (subchannel == 0x08 && sector_size > 96) {
                sector_size -= 96;
            }

            t = parse_add_track(pc);
            t->number = point;
            t->abs_start = cursor;
            t->index0 = pregap;
            t->index1 = length;
            t->length = length;
            t->file_offset = start_offset;
            t->sector_size = sector_size;
            t->adr_ctl = tb[2];
            if (mds_track_mode(mode, t) < 0) {
                error_setg(errp, "cdda: unsupported MDS track mode 0x%02x",
                           mode);
                ret = -EINVAL;
                goto out;
            }
            if (!t->audio) {
                if (sector_size == 2352) {
                    t->data_off = (t->mode == 1) ? 16 : 24;
                } else if (sector_size == 2336) {
                    t->data_off = 8;
                }
            }

            fname = mds_track_filename(data, len, footer_off, mds_name);
            t->file = parse_add_file(pc, fname);
            g_free(fname);

            cursor += pregap + length;
        }
    }

out:
    if (ret == 0 && pc->ntracks == 0) {
        error_setg(errp, "cdda: MDS image contains no tracks");
        ret = -EINVAL;
    }
    return ret;
}

/* ------------------------------------------------------------------ */
/* Layout                                                             */

static int64_t cdda_fd_size(BDRVCDDAState *s, int file)
{
    off_t cur, end;

    if (file < 0 || file >= s->nfiles) {
        return 0;
    }
    cur = lseek(s->fds[file], 0, SEEK_CUR);
    end = lseek(s->fds[file], 0, SEEK_END);
    if (cur >= 0) {
        lseek(s->fds[file], cur, SEEK_SET);
    }
    return end < 0 ? 0 : (int64_t)end;
}

static int cdda_build_layout(BDRVCDDAState *s, ParseCtx *pc, bool is_mds,
                             Error **errp)
{
    int64_t total = 0;
    int64_t shift;
    int i;

    if (is_mds) {
        shift = pc->tracks[0].abs_start + pc->tracks[0].index0;
        for (i = 0; i < pc->ntracks; i++) {
            ParseTrack *pt = &pc->tracks[i];
            int64_t start = pt->abs_start + pt->index0;

            pt->length = pt->index1;
            s->tracks[i].info.number = pt->number;
            s->tracks[i].info.audio = pt->audio;
            s->tracks[i].info.adr_ctl = pt->adr_ctl;
            s->tracks[i].info.mode = pt->mode;
            s->tracks[i].info.sector_size = pt->sector_size;
            s->tracks[i].info.start_lba = start - shift;
            s->tracks[i].info.pregap = pt->index0;
            s->tracks[i].info.length = pt->length;
            s->tracks[i].pregap_in_file = false;
            s->tracks[i].mode = pt->mode;
            s->tracks[i].file = pt->file;
            s->tracks[i].file_offset = pt->file_offset;
            total = start + pt->length - shift;
        }
    } else {
        int f;

        /*
         * CUE INDEX times are in CD frames (1/75 s), but a data track's
         * frame occupies only sector_size bytes of the file.  Walk the
         * tracks of every file in order and accumulate byte offsets, so
         * mixed-mode images (MODE1/2048 data plus 2352-byte audio in one
         * FILE) land on the right offsets.
         */
        for (f = 0; f < pc->nfiles; f++) {
            int64_t byte_off = 0;
            int64_t file_size = cdda_fd_size(s, f);

            for (i = 0; i < pc->ntracks; i++) {
                ParseTrack *pt = &pc->tracks[i];
                int64_t start_frame, pregap, end_frame, len_frames;
                int k;

                if (pt->file != f) {
                    continue;
                }
                if (pt->index1 < 0) {
                    error_setg(errp, "cdda: track %d has no INDEX 01",
                               pt->number);
                    return -EINVAL;
                }
                start_frame = pt->index0 >= 0 ? pt->index0 : pt->index1;
                if (start_frame < 0 || pt->index1 < start_frame) {
                    error_setg(errp, "cdda: track %d has invalid INDEX",
                               pt->number);
                    return -EINVAL;
                }
                pregap = pt->index1 - start_frame;

                end_frame = -1;
                for (k = i + 1; k < pc->ntracks; k++) {
                    ParseTrack *nt = &pc->tracks[k];

                    if (nt->file == f) {
                        end_frame = nt->index0 >= 0 ?
                                    nt->index0 : nt->index1;
                        break;
                    }
                }
                if (end_frame < 0) {
                    int64_t remain = file_size - byte_off -
                                     pregap * pt->sector_size;

                    if (remain < 0 || remain % pt->sector_size) {
                        error_setg(errp,
                                   "cdda: track %d length does not match file",
                                   pt->number);
                        return -EINVAL;
                    }
                    len_frames = remain / pt->sector_size;
                } else {
                    len_frames = end_frame - pt->index1;
                }
                if (len_frames < 0) {
                    error_setg(errp, "cdda: track %d has negative length",
                               pt->number);
                    return -EINVAL;
                }

                pt->length = len_frames;
                pt->file_offset = byte_off + pregap * pt->sector_size;
                byte_off += (pregap + len_frames) * pt->sector_size;
            }
        }

        for (i = 0; i < pc->ntracks; i++) {
            ParseTrack *pt = &pc->tracks[i];
            int64_t start_frame = pt->index0 >= 0 ?
                                  pt->index0 : pt->index1;
            int64_t pregap = pt->index1 - start_frame;

            if (i == 0) {
                /* Guest LBA 0 is INDEX 01 of the first track. */
                s->tracks[i].info.start_lba = 0;
                total = pt->length;
            } else {
                s->tracks[i].info.start_lba = total + pregap;
                total += pregap + pt->length;
            }
            s->tracks[i].info.number = pt->number;
            s->tracks[i].info.audio = pt->audio;
            s->tracks[i].info.adr_ctl = pt->adr_ctl;
            s->tracks[i].info.mode = pt->mode;
            s->tracks[i].info.sector_size = pt->sector_size;
            s->tracks[i].info.pregap = pregap;
            s->tracks[i].info.length = pt->length;
            s->tracks[i].pregap_in_file = pregap > 0;
            s->tracks[i].mode = pt->mode;
            s->tracks[i].file = pt->file;
            s->tracks[i].file_offset = pt->file_offset;
        }
    }

    s->total_lba = total > 0 ? total : 0;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Host file access                                                   */

static int cdda_read_file(BDRVCDDAState *s, int file, int64_t off,
                          void *buf, int bytes)
{
    int ret;

    if (file < 0 || file >= s->nfiles || off < 0) {
        return -1;
    }
    qemu_mutex_lock(&s->lock);
    if (lseek(s->fds[file], off, SEEK_SET) != off) {
        qemu_mutex_unlock(&s->lock);
        return -1;
    }
    ret = read(s->fds[file], buf, bytes);
    qemu_mutex_unlock(&s->lock);
    return ret < 0 ? -1 : ret;
}

static void cdda_fill_raw_header(uint8_t *buf, int64_t lba, int mode)
{
    int64_t v = lba + 150;

    buf[0] = 0x00;
    memset(buf + 1, 0xff, 10);
    buf[11] = 0x00;
    buf[12] = (v / (60 * 75)) & 0xff;
    buf[13] = (v / 75) % 60;
    buf[14] = v % 75;
    buf[15] = mode == 1 ? 0x01 : 0x02;
}

/*
 * Read the 2048-byte logical payload of an LBA.  Audio tracks and pregaps
 * read back as zeroes.
 */
static void cdda_read_user(BlockDriverState *bs, int64_t lba, uint8_t *out)
{
    BDRVCDDAState *s = bs->opaque;
    CDDATrackInternal *t = NULL;
    uint8_t tmp[2352];
    int i;
    int64_t rel;

    memset(out, 0, 2048);
    for (i = 0; i < s->ntracks; i++) {
        t = &s->tracks[i];
        if (lba >= t->info.start_lba &&
            lba < t->info.start_lba + t->info.length) {
            break;
        }
    }
    if (i == s->ntracks || t->info.audio) {
        return;
    }
    if (t->info.sector_size > (int)sizeof(tmp)) {
        return;
    }
    rel = lba - t->info.start_lba;
    if (cdda_read_file(s, t->file,
                       t->file_offset + rel * t->info.sector_size,
                       tmp, t->info.sector_size) != t->info.sector_size) {
        return;
    }
    switch (t->info.sector_size) {
    case 2048:
        memcpy(out, tmp, 2048);
        break;
    case 2352:
        memcpy(out, tmp + (t->mode == 1 ? 16 : 24), 2048);
        break;
    case 2336:
        memcpy(out, tmp + 8, 2048);
        break;
    default:
        break;
    }
}

static int cdda_read_track_raw(BDRVCDDAState *s, CDDATrackInternal *t,
                               int64_t lba, uint8_t *buf, bool *audio)
{
    int64_t rel = lba - t->info.start_lba;
    uint8_t tmp[2352];
    int64_t off;

    *audio = t->info.audio;
    memset(buf, 0, 2352);

    if (t->info.audio) {
        if (t->info.sector_size == 2352) {
            off = t->file_offset + rel * 2352;
            cdda_read_file(s, t->file, off, buf, 2352);
        }
        return 0;
    }

    switch (t->info.sector_size) {
    case 2352:
        off = t->file_offset + rel * 2352;
        cdda_read_file(s, t->file, off, buf, 2352);
        break;
    case 2336:
        off = t->file_offset + rel * 2336;
        if (cdda_read_file(s, t->file, off, tmp, 2336) == 2336) {
            cdda_fill_raw_header(buf, lba, t->mode);
            memcpy(buf + 16, tmp, 2336);
        }
        break;
    case 2048:
        off = t->file_offset + rel * 2048;
        if (cdda_read_file(s, t->file, off, tmp, 2048) == 2048) {
            cdda_fill_raw_header(buf, lba, t->mode);
            memcpy(buf + 16, tmp, 2048);
        }
        break;
    default:
        break;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Public helpers                                                     */

bool cdda_is_cdda(BlockDriverState *bs)
{
    return bs && bs->drv && bs->drv->format_name &&
           !strcmp(bs->drv->format_name, "cdda");
}

static BlockDriverState *cdda_find(BlockDriverState *bs, int depth)
{
    BlockDriverState *ret;

    if (!bs || depth > 16) {
        return NULL;
    }
    if (cdda_is_cdda(bs)) {
        return bs;
    }
    if (bs->backing) {
        ret = cdda_find(bs->backing->bs, depth + 1);
        if (ret) {
            return ret;
        }
    }
    if (bs->file) {
        ret = cdda_find(bs->file->bs, depth + 1);
        if (ret) {
            return ret;
        }
    }
    return NULL;
}

BlockDriverState *cdda_find_node(BlockDriverState *bs)
{
    return cdda_find(bs, 0);
}

int cdda_get_track_count(BlockDriverState *bs)
{
    BDRVCDDAState *s;

    if (!cdda_is_cdda(bs)) {
        return -1;
    }
    s = bs->opaque;
    return s->ntracks;
}

const CDDATrackInfo *cdda_get_track(BlockDriverState *bs, int index)
{
    BDRVCDDAState *s;

    if (!cdda_is_cdda(bs)) {
        return NULL;
    }
    s = bs->opaque;
    if (index < 0 || index >= s->ntracks) {
        return NULL;
    }
    return &s->tracks[index].info;
}

int64_t cdda_total_lba(BlockDriverState *bs)
{
    BDRVCDDAState *s;

    if (!cdda_is_cdda(bs)) {
        return -1;
    }
    s = bs->opaque;
    return s->total_lba;
}

int cdda_lookup(BlockDriverState *bs, int64_t lba, int *track_no, int *index_no)
{
    BDRVCDDAState *s;
    int i;

    if (!cdda_is_cdda(bs)) {
        return -1;
    }
    s = bs->opaque;
    for (i = 0; i < s->ntracks; i++) {
        CDDATrackInternal *t = &s->tracks[i];

        if (lba >= t->info.start_lba &&
            lba < t->info.start_lba + t->info.length) {
            if (track_no) {
                *track_no = t->info.number;
            }
            if (index_no) {
                *index_no = 1;
            }
            return i;
        }
        if (t->info.pregap > 0 &&
            lba >= t->info.start_lba - t->info.pregap &&
            lba < t->info.start_lba) {
            if (track_no) {
                *track_no = t->info.number;
            }
            if (index_no) {
                *index_no = 0;
            }
            return i;
        }
    }
    return -1;
}

int cdda_read_raw(BlockDriverState *bs, int64_t lba, uint8_t *buf, bool *audio)
{
    BDRVCDDAState *s;
    int i;

    if (!cdda_is_cdda(bs)) {
        return -EINVAL;
    }
    s = bs->opaque;
    if (audio) {
        *audio = false;
    }
    for (i = 0; i < s->ntracks; i++) {
        CDDATrackInternal *t = &s->tracks[i];

        if (lba >= t->info.start_lba &&
            lba < t->info.start_lba + t->info.length) {
            return cdda_read_track_raw(s, t, lba, buf, audio);
        }
        if (t->info.pregap > 0 &&
            lba >= t->info.start_lba - t->info.pregap &&
            lba < t->info.start_lba) {
            if (t->pregap_in_file && t->info.audio) {
                int64_t rel = lba - t->info.start_lba;
                int64_t off = t->file_offset + rel * 2352;

                memset(buf, 0, 2352);
                cdda_read_file(s, t->file, off, buf, 2352);
                if (audio) {
                    *audio = true;
                }
                return 0;
            }
            memset(buf, 0, 2352);
            if (audio) {
                *audio = t->info.audio;
            }
            return 0;
        }
    }
    memset(buf, 0, 2352);
    if (audio) {
        *audio = true;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Block driver                                                       */

/*
 * Replace a leading "*.<ext>" by the MDS file name with the given extension,
 * matching libmirage's behaviour.
 */
static char *cdda_resolve_star(const char *name, const char *mds_name)
{
    const char *ext;
    const char *base_end;
    const char *mds_base;

    if (name[0] != '*' || name[1] != '.' || !mds_name) {
        return g_strdup(name);
    }
    ext = name + 2;
    mds_base = strrchr(mds_name, '\\');
    if (!mds_base) {
        mds_base = strrchr(mds_name, '/');
    }
    mds_base = mds_base ? mds_base + 1 : mds_name;
    base_end = strrchr(mds_base, '.');
    if (!base_end) {
        base_end = mds_base + strlen(mds_base);
    }
    return g_strdup_printf("%.*s.%s", (int)(base_end - mds_base), mds_base,
                           ext);
}

static int cdda_probe(const uint8_t *buf, int buf_size, const char *filename)
{
    if (buf_size >= 16 && !memcmp(buf, "MEDIA DESCRIPTOR", 16)) {
        return 100;
    }
    if (buf_size >= 4) {
        int i = 0;

        /* skip a UTF-8 BOM and white space */
        if (buf_size >= 3 && buf[0] == 0xef && buf[1] == 0xbb &&
            buf[2] == 0xbf) {
            i = 3;
        }
        while (i < buf_size &&
               (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\r' ||
                buf[i] == '\n')) {
            i++;
        }
        if (i + 5 <= buf_size &&
            (!memcmp(buf + i, "FILE ", 5) ||
             !memcmp(buf + i, "REM ", 4) ||
             !memcmp(buf + i, "TRACK", 5))) {
            return 50;
        }
    }
    return 0;
}

static int cdda_open(BlockDriverState *bs, QDict *options, int flags,
                     Error **errp)
{
    BDRVCDDAState *s = bs->opaque;
    ParseCtx pc = { 0 };
    uint8_t *sheet = NULL;
    int64_t size = 0;
    char *dirname = NULL;
    const char *base_name;
    Error *local_err = NULL;
    bool is_mds;
    int i, ret = 0;

    GLOBAL_STATE_CODE();

    qemu_mutex_init(&s->lock);

    ret = bdrv_open_file_child(NULL, options, "file", bs, errp);
    if (ret < 0) {
        return ret;
    }

    {
        GRAPH_RDLOCK_GUARD_MAINLOOP();

        size = bdrv_getlength(bs->file->bs);
        if (size < 0) {
            error_setg_errno(errp, -size, "cdda: cannot read image size");
            return size;
        }
        if (size > CDDA_MAX_SHEET_SIZE) {
            error_setg(errp, "cdda: disc description is too large");
            return -EFBIG;
        }
        sheet = g_malloc(size + 2);
        memset(sheet, 0, size + 2);
        if (size > 0) {
            ret = bdrv_pread(bs->file, 0, size, sheet, 0);
            if (ret < 0) {
                error_setg_errno(errp, -ret,
                                 "cdda: cannot read disc description");
                g_free(sheet);
                return ret;
            }
        }
        dirname = bdrv_dirname(bs->file->bs, &local_err);
        if (!dirname) {
            error_free(local_err);
            local_err = NULL;
        }
    }

    base_name = strrchr(bs->filename, '\\');
    if (!base_name) {
        base_name = strrchr(bs->filename, '/');
    }
    base_name = base_name ? base_name + 1 : bs->filename;

    is_mds = size >= 16 && !memcmp(sheet, "MEDIA DESCRIPTOR", 16);
    if (is_mds) {
        ret = cdda_parse_mds(sheet, size, base_name, &pc, errp);
    } else {
        ret = cdda_parse_cue((const char *)sheet, size, &pc, errp);
    }
    if (ret < 0) {
        goto out;
    }

    if (pc.nfiles == 0) {
        error_setg(errp, "cdda: no data file referenced");
        ret = -EINVAL;
        goto out;
    }

    s->nfiles = pc.nfiles;
    s->fds = g_new0(int, s->nfiles);
    s->names = g_new0(char *, s->nfiles);
    for (i = 0; i < s->nfiles; i++) {
        s->fds[i] = -1;
    }

    for (i = 0; i < pc.nfiles; i++) {
        char *resolved;
        char *path;
        int fd;

        resolved = cdda_resolve_star(pc.files[i].name, base_name);
        if (path_is_absolute(resolved)) {
            path = g_strdup(resolved);
        } else if (dirname) {
            path = g_build_filename(dirname, resolved, NULL);
        } else {
            path = g_strdup(resolved);
        }
        g_free(resolved);

        fd = qemu_open_old(path, O_RDONLY | O_BINARY | O_LARGEFILE);
        if (fd < 0) {
            error_setg_errno(errp, errno, "cdda: cannot open '%s'", path);
            g_free(path);
            ret = -EINVAL;
            goto out;
        }
        s->fds[i] = fd;
        s->names[i] = g_strdup(pc.files[i].name);
        g_free(path);
    }

    s->tracks = g_new0(CDDATrackInternal, pc.ntracks);
    s->ntracks = pc.ntracks;

    ret = cdda_build_layout(s, &pc, is_mds, errp);
    if (ret < 0) {
        goto out;
    }

    bs->total_sectors = s->total_lba * 4;

out:
    g_free(sheet);
    g_free(dirname);
    parse_ctx_destroy(&pc);
    if (ret < 0) {
        for (i = 0; i < s->nfiles; i++) {
            if (s->fds && s->fds[i] >= 0) {
                qemu_close(s->fds[i]);
            }
            g_free(s->names ? s->names[i] : NULL);
        }
        g_free(s->fds);
        g_free(s->names);
        g_free(s->tracks);
        s->fds = NULL;
        s->names = NULL;
        s->tracks = NULL;
        s->nfiles = 0;
        s->ntracks = 0;
    }
    return ret;
}

static void cdda_close(BlockDriverState *bs)
{
    BDRVCDDAState *s = bs->opaque;
    int i;

    for (i = 0; i < s->nfiles; i++) {
        if (s->fds && s->fds[i] >= 0) {
            qemu_close(s->fds[i]);
        }
        g_free(s->names ? s->names[i] : NULL);
    }
    g_free(s->fds);
    g_free(s->names);
    g_free(s->tracks);
    s->fds = NULL;
    s->names = NULL;
    s->tracks = NULL;
    s->nfiles = 0;
    s->ntracks = 0;
    qemu_mutex_destroy(&s->lock);
}

static int coroutine_fn GRAPH_RDLOCK
cdda_co_preadv(BlockDriverState *bs, int64_t offset, int64_t bytes,
               QEMUIOVector *qiov, BdrvRequestFlags flags)
{
    int64_t done = 0;

    while (done < bytes) {
        int64_t pos = offset + done;
        int64_t lba = pos / 2048;
        int in_sector = pos % 2048;
        int chunk = MIN((int64_t)(2048 - in_sector), bytes - done);
        uint8_t buf[2048];

        cdda_read_user(bs, lba, buf);
        qemu_iovec_from_buf(qiov, done, buf + in_sector, chunk);
        done += chunk;
    }
    return 0;
}

static BlockDriver bdrv_cdda = {
    .format_name         = "cdda",
    .instance_size       = sizeof(BDRVCDDAState),
    .bdrv_probe          = cdda_probe,
    .bdrv_open           = cdda_open,
    .bdrv_close          = cdda_close,
    .bdrv_child_perm     = bdrv_default_perms,
    .bdrv_co_preadv      = cdda_co_preadv,
    .is_format           = true,
};

static void bdrv_cdda_init(void)
{
    bdrv_register(&bdrv_cdda);
}

block_init(bdrv_cdda_init);
