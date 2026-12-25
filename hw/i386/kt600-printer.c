/*
 * Virtual ESC/P dot-matrix printer for the MoeRain C-KT600L machine.
 *
 * The printer is exposed through an internal chardev used as the default
 * LPT1 backend.  Bytes written by the guest to the parallel port are
 * interpreted as a useful subset of ESC/P and rasterised onto a
 * 241mm x 279mm continuous-feed page at 180 DPI.  The result is written
 * as a 1-bit grayscale PDF to ./output/printer-YYYY-MM-DD-HH-MM-SS.pdf.
 *
 * This file is part of a personal, non-upstream fork.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <time.h>
#include <zlib.h>
#include "chardev/char.h"
#include "hw/i386/kt600-printer.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qom/object.h"
#include "system/system.h"
#include "ui/vgafont.h"

#define TYPE_CHARDEV_KT600_PRINTER "chardev-kt600-printer"
OBJECT_DECLARE_SIMPLE_TYPE(PrinterChardev, CHARDEV_KT600_PRINTER)

/* 241mm x 279mm at 180 DPI (1-bit monochrome) */
#define PRINTER_DPI          180
#define PAGE_WIDTH           1708
#define PAGE_HEIGHT          1977
#define PAGE_STRIDE          ((PAGE_WIDTH + 7) / 8)
#define PAGE_BYTES           ((size_t)PAGE_STRIDE * PAGE_HEIGHT)

#define PDF_MEDIA_WIDTH      "683.15"
#define PDF_MEDIA_HEIGHT     "790.87"

#define MAX_TAB_STOPS        32
#define FLUSH_DELAY_MS       500

typedef enum {
    ESC_STATE_IDLE = 0,
    ESC_STATE_CMD,
    ESC_STATE_PARAM,
    ESC_STATE_TABS,
    ESC_STATE_GRAPHICS,
} PrinterEscState;

typedef struct PrinterPage {
    uint8_t *data;
    size_t len;
} PrinterPage;

struct PrinterChardev {
    Chardev parent;

    /* current page bitmap */
    uint8_t *page;
    bool page_has_content;

    /* completed pages, compressed with zlib */
    GArray *pages;

    /* output file */
    char *output_path;
    bool dirty;
    bool flush_pending;
    QEMUTimer *flush_timer;
    Notifier exit_notifier;
    bool exit_notifier_registered;

    /* print position and character attributes (all in 180 DPI dots) */
    int x;
    int y;
    int left_margin;
    int right_margin;
    int line_spacing;
    int page_height_dots;
    int interchar;
    int cpi;
    bool condensed;
    bool double_width;
    bool double_height;
    bool bold;
    bool double_strike;
    int underline;

    /* tab stops in character columns */
    int tab_stops[MAX_TAB_STOPS];
    int tab_count;

    /* ESC/P parser state */
    PrinterEscState esc_state;
    uint8_t esc_cmd;
    uint8_t esc_params[4];
    int esc_param_count;
    int esc_param_need;

    /* raster graphics state */
    unsigned gfx_remaining;
    int gfx_bytes_per_col;
    int gfx_col_pos;
    uint8_t gfx_col[3];
    int gfx_hstep;
    int gfx_vstep;
};

static void printer_reset(PrinterChardev *d)
{
    d->x = 0;
    d->y = 0;
    d->left_margin = 0;
    d->right_margin = PAGE_WIDTH;
    d->line_spacing = 30;       /* 1/6 inch */
    d->page_height_dots = 66 * 30;
    d->interchar = 0;
    d->cpi = 10;
    d->condensed = false;
    d->double_width = false;
    d->double_height = false;
    d->bold = false;
    d->double_strike = false;
    d->underline = 0;
    d->tab_count = 0;
    d->esc_state = ESC_STATE_IDLE;
    d->esc_param_count = 0;
    d->esc_param_need = 0;
    d->gfx_remaining = 0;
}

static void printer_set_pixel(PrinterChardev *d, int x, int y)
{
    if (x < 0 || x >= d->right_margin || x >= PAGE_WIDTH ||
        y < 0 || y >= PAGE_HEIGHT) {
        return;
    }
    d->page[(size_t)y * PAGE_STRIDE + (x >> 3)] |= 0x80 >> (x & 7);
    d->page_has_content = true;
}

static int printer_base_cell_width(const PrinterChardev *d)
{
    int w;

    switch (d->cpi) {
    case 12:
        w = 15;
        break;
    case 15:
        w = 12;
        break;
    default:
        w = 18;
        break;
    }
    if (d->condensed) {
        w = (w + 1) / 2;
    }
    return w;
}

static int printer_cell_width(const PrinterChardev *d)
{
    int w = printer_base_cell_width(d);

    if (d->double_width) {
        w *= 2;
    }
    return w + d->interchar;
}

static void printer_draw_char(PrinterChardev *d, uint8_t ch)
{
    const uint8_t *glyph = &vgafont16[(unsigned)ch * FONT_HEIGHT];
    int cell_w = printer_base_cell_width(d);
    int glyph_w = cell_w - 2;
    int glyph_h = d->double_height ? 48 : 24;
    int pass, passes;

    if (glyph_w < 6) {
        glyph_w = 6;
    }
    if (d->double_width) {
        glyph_w *= 2;
        cell_w *= 2;
    }

    passes = (d->bold || d->double_strike) ? 2 : 1;
    for (pass = 0; pass < passes; pass++) {
        int off = pass;
        int dy, dx;

        for (dy = 0; dy < glyph_h; dy++) {
            int sy = (dy * FONT_HEIGHT) / glyph_h;
            uint8_t row = glyph[sy];

            if (!row) {
                continue;
            }
            for (dx = 0; dx < glyph_w; dx++) {
                int sx = (dx * FONT_WIDTH) / glyph_w;
                if (row & (0x80 >> sx)) {
                    printer_set_pixel(d, d->x + dx + off, d->y + dy);
                }
            }
        }
    }

    if (d->underline) {
        int uy = d->y + glyph_h - 2;
        int dx;

        for (dx = 0; dx < cell_w; dx++) {
            printer_set_pixel(d, d->x + dx, uy);
            if (d->underline >= 2) {
                printer_set_pixel(d, d->x + dx, uy + 1);
            }
        }
    }

    d->x += cell_w + d->interchar;
}

static void printer_form_feed(PrinterChardev *d)
{
    if (d->page_has_content) {
        uint8_t *z = NULL;
        uLongf dest_len = compressBound((uLong)PAGE_BYTES);

        z = g_malloc(dest_len);
        if (compress2(z, &dest_len, d->page, (uLong)PAGE_BYTES,
                      Z_DEFAULT_COMPRESSION) == Z_OK) {
            PrinterPage p = { .data = z, .len = (size_t)dest_len };
            g_array_append_val(d->pages, p);
            z = NULL;
        }
        g_free(z);
    }

    memset(d->page, 0, PAGE_BYTES);
    d->page_has_content = false;
    d->x = d->left_margin;
    d->y = 0;
    d->dirty = true;
}

static void printer_line_feed(PrinterChardev *d)
{
    d->y += d->line_spacing;
    if (d->y >= d->page_height_dots) {
        printer_form_feed(d);
    }
}

static void printer_tab(PrinterChardev *d)
{
    int cell_w = printer_base_cell_width(d) * (d->double_width ? 2 : 1);
    int col = cell_w > 0 ? (d->x - d->left_margin) / cell_w : 0;
    int next = -1;
    int i;

    if (cell_w <= 0) {
        return;
    }
    if (d->tab_count > 0) {
        for (i = 0; i < d->tab_count; i++) {
            if (d->tab_stops[i] > col) {
                next = d->tab_stops[i];
                break;
            }
        }
        if (next < 0) {
            next = col + 8;
        }
    } else {
        next = (col / 8 + 1) * 8;
    }
    d->x = d->left_margin + next * cell_w;
}

static void printer_start_graphics(PrinterChardev *d, unsigned columns,
                                   int bytes_per_col, int hstep, int vstep)
{
    d->gfx_remaining = columns;
    d->gfx_bytes_per_col = bytes_per_col;
    d->gfx_col_pos = 0;
    memset(d->gfx_col, 0, sizeof(d->gfx_col));
    d->gfx_hstep = hstep;
    d->gfx_vstep = vstep;
    d->esc_state = columns > 0 ? ESC_STATE_GRAPHICS : ESC_STATE_IDLE;
}

static void printer_graphics_byte(PrinterChardev *d, uint8_t c)
{
    int pin, b, bit;

    d->gfx_col[d->gfx_col_pos++] = c;
    if (d->gfx_col_pos < d->gfx_bytes_per_col) {
        return;
    }

    for (pin = 0; pin < d->gfx_bytes_per_col * 8; pin++) {
        b = pin / 8;
        bit = pin % 8;
        if (d->gfx_col[b] & (1u << bit)) {
            printer_set_pixel(d, d->x, d->y + pin * d->gfx_vstep);
        }
    }

    d->x += d->gfx_hstep;
    d->gfx_col_pos = 0;
    if (--d->gfx_remaining == 0) {
        d->esc_state = ESC_STATE_IDLE;
    }
}

static void printer_exec_esc(PrinterChardev *d)
{
    uint8_t p0 = d->esc_params[0];
    uint8_t p1 = d->esc_param_need > 1 ? d->esc_params[1] : 0;
    uint8_t p2 = d->esc_param_need > 2 ? d->esc_params[2] : 0;
    int n = p0;

    switch (d->esc_cmd) {
    case '3':
        d->line_spacing = n > 0 ? n : 1;
        break;
    case 'A':
        d->line_spacing = n > 0 ? n * 3 : 1;
        break;
    case 'J':
        d->y += (n * 180) / 216;
        break;
    case 'j':
        d->y -= (n * 180) / 216;
        if (d->y < 0) {
            d->y = 0;
        }
        break;
    case 'l':
        d->left_margin = n * 18;
        if (d->left_margin > PAGE_WIDTH) {
            d->left_margin = PAGE_WIDTH;
        }
        if (d->x < d->left_margin) {
            d->x = d->left_margin;
        }
        break;
    case 'Q':
        d->right_margin = PAGE_WIDTH - n * 18;
        if (d->right_margin < d->left_margin) {
            d->right_margin = d->left_margin;
        }
        break;
    case '$':
        d->x = d->left_margin + (p0 | (p1 << 8));
        break;
    case '\\': {
        int16_t delta = (int16_t)(p0 | (p1 << 8));
        d->x += delta;
        if (d->x < 0) {
            d->x = 0;
        }
        break;
    }
    case 'W':
        d->double_width = n != 0;
        break;
    case 'w':
        d->double_height = n != 0;
        break;
    case '-':
        d->underline = n;
        break;
    case ' ':
        d->interchar = (n * 3) / 2;
        break;
    case 'C':
        if (n == 0) {
            /* ESC C NUL n form */
            d->esc_cmd = 'c';
            d->esc_param_count = 0;
            d->esc_param_need = 1;
            d->esc_state = ESC_STATE_PARAM;
            return;
        }
        d->page_height_dots = n * d->line_spacing;
        break;
    case 'c':
        if (n > 0) {
            /* ESC C NUL n: page length in inches */
            d->page_height_dots = n * PRINTER_DPI;
        }
        break;
    case 'K':
        printer_start_graphics(d, p0 | (p1 << 8), 1, 3, 2);
        break;
    case 'L':
    case 'Y':
        printer_start_graphics(d, p0 | (p1 << 8), 1, 2, 2);
        break;
    case 'Z':
        printer_start_graphics(d, p0 | (p1 << 8), 1, 1, 2);
        break;
    case '*': {
        int mode = p0;
        unsigned columns = p1 | (p2 << 8);
        bool is24 = mode >= 32;
        int hstep;

        if (is24) {
            switch (mode) {
            case 32:
                hstep = 3;
                break;
            case 33:
            case 38:
                hstep = 2;
                break;
            default:
                hstep = 1;
                break;
            }
        } else {
            switch (mode) {
            case 0:
                hstep = 3;
                break;
            case 1:
            case 2:
                hstep = 2;
                break;
            default:
                hstep = 1;
                break;
            }
        }
        printer_start_graphics(d, columns, is24 ? 3 : 1, hstep,
                               is24 ? 1 : 2);
        break;
    }
    default:
        break;
    }
}

static void printer_esc_cmd(PrinterChardev *d, uint8_t c)
{
    switch (c) {
    case '@':
        printer_reset(d);
        return;
    case 'E':
        d->bold = true;
        break;
    case 'F':
        d->bold = false;
        break;
    case 'G':
        d->double_strike = true;
        break;
    case 'H':
        d->double_strike = false;
        break;
    case 'M':
        d->cpi = 12;
        break;
    case 'P':
        d->cpi = 10;
        break;
    case 'g':
        d->cpi = 15;
        break;
    case '0':
        d->line_spacing = 22;   /* 1/8 inch */
        break;
    case '1':
        d->line_spacing = 18;   /* 7/72 inch */
        break;
    case '2':
        d->line_spacing = 30;   /* 1/6 inch */
        break;
    case 'D':
        d->tab_count = 0;
        d->esc_state = ESC_STATE_TABS;
        return;
    case 'K':
    case 'L':
    case 'Y':
    case 'Z':
    case '$':
    case '\\':
        d->esc_cmd = c;
        d->esc_param_count = 0;
        d->esc_param_need = 2;
        d->esc_state = ESC_STATE_PARAM;
        return;
    case '*':
        d->esc_cmd = c;
        d->esc_param_count = 0;
        d->esc_param_need = 3;
        d->esc_state = ESC_STATE_PARAM;
        return;
    case '3':
    case 'A':
    case 'J':
    case 'j':
    case 'l':
    case 'Q':
    case 'C':
    case ' ':
    case 'W':
    case 'w':
    case '-':
    case 't':
    case 'k':
    case 'x':
    case '%':
        d->esc_cmd = c;
        d->esc_param_count = 0;
        d->esc_param_need = 1;
        d->esc_state = ESC_STATE_PARAM;
        return;
    default:
        break;
    }
    d->esc_state = ESC_STATE_IDLE;
}

static void printer_process_byte(PrinterChardev *d, uint8_t c)
{
    switch (d->esc_state) {
    case ESC_STATE_GRAPHICS:
        printer_graphics_byte(d, c);
        return;
    case ESC_STATE_TABS:
        if (c == 0) {
            d->esc_state = ESC_STATE_IDLE;
        } else if (d->tab_count < MAX_TAB_STOPS) {
            d->tab_stops[d->tab_count++] = c;
        }
        return;
    case ESC_STATE_CMD:
        printer_esc_cmd(d, c);
        return;
    case ESC_STATE_PARAM:
        d->esc_params[d->esc_param_count++] = c;
        if (d->esc_param_count >= d->esc_param_need) {
            d->esc_state = ESC_STATE_IDLE;
            printer_exec_esc(d);
        }
        return;
    case ESC_STATE_IDLE:
    default:
        break;
    }

    switch (c) {
    case 0x00:
    case 0x7f:
        break;
    case 0x08:  /* BS */
        d->x -= printer_cell_width(d);
        if (d->x < d->left_margin) {
            d->x = d->left_margin;
        }
        break;
    case 0x09:  /* HT */
        printer_tab(d);
        break;
    case 0x0a:  /* LF */
    case 0x0b:  /* VT */
        printer_line_feed(d);
        break;
    case 0x0c:  /* FF */
        printer_form_feed(d);
        break;
    case 0x0d:  /* CR */
        d->x = d->left_margin;
        break;
    case 0x0e:  /* SO: double width on */
        d->double_width = true;
        break;
    case 0x0f:  /* SI: condensed on */
        d->condensed = true;
        break;
    case 0x12:  /* DC2: condensed off */
        d->condensed = false;
        break;
    case 0x14:  /* DC4: double width off */
        d->double_width = false;
        break;
    case 0x18:  /* CAN: cancel line / escape */
        d->esc_state = ESC_STATE_IDLE;
        break;
    case 0x1b:  /* ESC */
        d->esc_state = ESC_STATE_CMD;
        break;
    default:
        if (c >= 0x20) {
            printer_draw_char(d, c);
        }
        break;
    }
}

static uint8_t *printer_compress_page(const uint8_t *raw, size_t *out_len)
{
    uLongf dest_len = compressBound((uLong)PAGE_BYTES);
    uint8_t *dest = g_malloc(dest_len);

    if (compress2(dest, &dest_len, raw, (uLong)PAGE_BYTES,
                  Z_DEFAULT_COMPRESSION) != Z_OK) {
        g_free(dest);
        *out_len = 0;
        return NULL;
    }
    *out_len = (size_t)dest_len;
    return dest;
}

static void pdf_append(GByteArray *out, const void *data, size_t len)
{
    g_byte_array_append(out, data, len);
}

static void pdf_append_str(GByteArray *out, const char *str)
{
    pdf_append(out, str, strlen(str));
}

static void pdf_printf(GByteArray *out, const char *fmt, ...) G_GNUC_PRINTF(2, 3);

static void pdf_printf(GByteArray *out, const char *fmt, ...)
{
    char buf[256];
    int n;
    va_list ap;

    va_start(ap, fmt);
    n = g_vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        if ((size_t)n >= sizeof(buf)) {
            n = sizeof(buf) - 1;
        }
        pdf_append(out, buf, n);
    }
}

static void pdf_begin_obj(GByteArray *out, guint64 *offsets, int num)
{
    offsets[num] = out->len;
    pdf_printf(out, "%d 0 obj\n", num);
}

static void printer_write_pdf(PrinterChardev *d, GByteArray *out)
{
    int fd;
    ssize_t ret;

    fd = qemu_open_old(d->output_path,
                       O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0666);
    if (fd < 0) {
        warn_report("kt600-printer: could not write '%s': %s",
                    d->output_path, strerror(errno));
        return;
    }
    ret = qemu_write_full(fd, out->data, out->len);
    if (ret != (ssize_t)out->len) {
        warn_report("kt600-printer: short write to '%s'", d->output_path);
    }
    close(fd);
}

static void printer_flush_pdf(PrinterChardev *d)
{
    GByteArray *out;
    guint64 *offsets;
    uint8_t *cur_z = NULL;
    size_t cur_zlen = 0;
    unsigned completed, total, i;
    int size;
    guint64 xref_off;

    if (!d->output_path) {
        return;
    }

    completed = d->pages ? d->pages->len : 0;
    if (d->page_has_content) {
        cur_z = printer_compress_page(d->page, &cur_zlen);
        if (!cur_z) {
            return;
        }
    }
    total = completed + (cur_z ? 1 : 0);
    if (total == 0) {
        g_free(cur_z);
        return;
    }

    size = 3 + total * 3;
    offsets = g_new0(guint64, size);
    out = g_byte_array_new();

    pdf_append_str(out, "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n");

    /* 1: catalog */
    pdf_begin_obj(out, offsets, 1);
    pdf_append_str(out, "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");

    /* 2: pages tree */
    pdf_begin_obj(out, offsets, 2);
    pdf_append_str(out, "<< /Type /Pages /Kids [");
    for (i = 0; i < total; i++) {
        pdf_printf(out, "%d 0 R ", 3 + (int)i * 3);
    }
    pdf_printf(out, "] /Count %u >>\nendobj\n", total);

    /* pages, contents and images */
    for (i = 0; i < total; i++) {
        const uint8_t *zdata;
        size_t zlen;
        int page_obj = 3 + (int)i * 3;
        int content_obj = page_obj + 1;
        int image_obj = page_obj + 2;
        static const char content[] =
            "q " PDF_MEDIA_WIDTH " 0 0 " PDF_MEDIA_HEIGHT
            " 0 0 cm /Im0 Do Q\n";

        if (i < completed) {
            PrinterPage *p = &g_array_index(d->pages, PrinterPage, i);
            zdata = p->data;
            zlen = p->len;
        } else {
            zdata = cur_z;
            zlen = cur_zlen;
        }

        pdf_begin_obj(out, offsets, page_obj);
        pdf_printf(out,
                   "<< /Type /Page /Parent 2 0 R "
                   "/MediaBox [0 0 " PDF_MEDIA_WIDTH " " PDF_MEDIA_HEIGHT "] "
                   "/Resources << /XObject << /Im0 %d 0 R >> >> "
                   "/Contents %d 0 R >>\nendobj\n",
                   image_obj, content_obj);

        pdf_begin_obj(out, offsets, content_obj);
        pdf_printf(out, "<< /Length %zu >>\nstream\n", sizeof(content) - 1);
        pdf_append(out, content, sizeof(content) - 1);
        pdf_append_str(out, "endstream\nendobj\n");

        pdf_begin_obj(out, offsets, image_obj);
        pdf_printf(out,
                   "<< /Type /XObject /Subtype /Image "
                   "/Width %d /Height %d "
                   "/ColorSpace /DeviceGray /BitsPerComponent 1 "
                   "/Filter /FlateDecode /Decode [1 0] "
                   "/Length %zu >>\nstream\n",
                   PAGE_WIDTH, PAGE_HEIGHT, zlen);
        pdf_append(out, zdata, zlen);
        pdf_append_str(out, "\nendstream\nendobj\n");
    }

    xref_off = out->len;
    pdf_printf(out, "xref\n0 %d\n", size);
    pdf_append_str(out, "0000000000 65535 f \n");
    for (i = 1; i < (unsigned)size; i++) {
        pdf_printf(out, "%010" PRIu64 " 00000 n \n", offsets[i]);
    }
    pdf_printf(out,
               "trailer\n<< /Size %d /Root 1 0 R >>\n"
               "startxref\n%" PRIu64 "\n%%%%EOF\n",
               size, xref_off);

    printer_write_pdf(d, out);

    g_byte_array_free(out, TRUE);
    g_free(offsets);
    g_free(cur_z);
}

static void printer_ensure_output(PrinterChardev *d)
{
    time_t now;
    struct tm tm;
    char path[96];

    if (d->output_path) {
        return;
    }

    now = time(NULL);
    localtime_r(&now, &tm);
    snprintf(path, sizeof(path),
             "output/printer-%04d-%02d-%02d-%02d-%02d-%02d.pdf",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
    if (g_mkdir_with_parents("output", 0755) != 0) {
        warn_report("kt600-printer: could not create output directory: %s",
                    strerror(errno));
    }
    d->output_path = g_strdup(path);
}

static void printer_flush_timer_cb(void *opaque)
{
    PrinterChardev *d = opaque;

    d->flush_pending = false;
    if (d->dirty) {
        d->dirty = false;
        printer_flush_pdf(d);
    }
}

static void printer_schedule_flush(PrinterChardev *d)
{
    if (d->flush_pending) {
        return;
    }
    d->flush_pending = true;
    timer_mod(d->flush_timer,
              qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + FLUSH_DELAY_MS);
}

static void printer_exit_notify(Notifier *notifier, void *data)
{
    PrinterChardev *d = container_of(notifier, PrinterChardev, exit_notifier);

    if (d->dirty) {
        d->dirty = false;
        printer_flush_pdf(d);
    }
}

/* chardev interface */

static bool printer_chr_open(Chardev *chr, ChardevBackend *backend,
                             Error **errp)
{
    return true;
}

static int printer_chr_write(Chardev *chr, const uint8_t *buf, int len)
{
    PrinterChardev *d = CHARDEV_KT600_PRINTER(chr);
    int i;

    if (len <= 0) {
        return len;
    }

    printer_ensure_output(d);
    d->dirty = true;
    for (i = 0; i < len; i++) {
        printer_process_byte(d, buf[i]);
    }
    printer_schedule_flush(d);
    return len;
}

static void printer_chr_instance_init(Object *obj)
{
    PrinterChardev *d = CHARDEV_KT600_PRINTER(obj);

    d->page = g_malloc0(PAGE_BYTES);
    d->pages = g_array_new(false, true, sizeof(PrinterPage));
    printer_reset(d);
    d->flush_timer = timer_new_ms(QEMU_CLOCK_REALTIME,
                                  printer_flush_timer_cb, d);
    d->exit_notifier.notify = printer_exit_notify;
    qemu_add_exit_notifier(&d->exit_notifier);
    d->exit_notifier_registered = true;
}

static void printer_chr_finalize(Object *obj)
{
    PrinterChardev *d = CHARDEV_KT600_PRINTER(obj);
    unsigned i;

    if (d->exit_notifier_registered) {
        qemu_remove_exit_notifier(&d->exit_notifier);
        d->exit_notifier_registered = false;
    }
    if (d->flush_timer) {
        timer_free(d->flush_timer);
        d->flush_timer = NULL;
    }

    d->dirty = false;
    printer_flush_pdf(d);

    if (d->pages) {
        for (i = 0; i < d->pages->len; i++) {
            PrinterPage *p = &g_array_index(d->pages, PrinterPage, i);
            g_free(p->data);
        }
        g_array_free(d->pages, true);
        d->pages = NULL;
    }
    g_free(d->page);
    d->page = NULL;
    g_free(d->output_path);
    d->output_path = NULL;
}

static void printer_chr_class_init(ObjectClass *oc, const void *data)
{
    ChardevClass *cc = CHARDEV_CLASS(oc);

    cc->internal = true;
    cc->chr_open = printer_chr_open;
    cc->chr_write = printer_chr_write;
}

static const TypeInfo printer_chr_type_info = {
    .name = TYPE_CHARDEV_KT600_PRINTER,
    .parent = TYPE_CHARDEV,
    .instance_size = sizeof(PrinterChardev),
    .instance_init = printer_chr_instance_init,
    .instance_finalize = printer_chr_finalize,
    .class_init = printer_chr_class_init,
};

/* machine integration */

void kt600_printer_attach(Error **errp)
{
    Chardev *chr;
    Chardev *old = parallel_hds[0];

    chr = qemu_chardev_new("kt600-printer", TYPE_CHARDEV_KT600_PRINTER,
                           NULL, NULL, errp);
    if (!chr) {
        return;
    }

    if (old) {
        object_unparent(OBJECT(old));
    }
    parallel_hds[0] = chr;
}

static void kt600_printer_register_types(void)
{
    type_register_static(&printer_chr_type_info);
}

type_init(kt600_printer_register_types)
