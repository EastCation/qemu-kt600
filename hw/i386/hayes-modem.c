/*
 * Hayes-compatible dial-up modem with a built-in PPP stack and slirp
 * networking, for the MoeRain C-KT600L (VIA KT600 + VT8237) machine.
 *
 * -device hayes-modem,attach=COM2
 *
 * The device creates a private ISA 16550A UART on the requested COM port and
 * attaches an internal character backend implementing a small Hayes modem.
 * In command mode the usual AT commands are accepted; dialing a number made
 * only of zeroes and dots ("0", "000000000000", "0.0.0.0", ...) brings the
 * modem on-line and reports CONNECT 33600.  In data mode the backend runs a
 * PPP server (LCP + IPCP, no authentication) and forwards IPv4 packets into a
 * private slirp instance on 10.0.3.0/24 (host 10.0.3.2, guest 10.0.3.15,
 * DNS 10.0.3.3).
 *
 * This file is part of a personal, non-upstream fork.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "chardev/char.h"
#include "chardev/char-serial.h"
#include "hw/char/serial-isa.h"
#include "hw/core/qdev-properties.h"
#include "hw/isa/isa.h"
#include "net/clients.h"
#include "net/net.h"
#include "qapi/error.h"
#include "qapi/qapi-types-net.h"
#include "qemu/error-report.h"
#include "qemu/fifo8.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qom/object.h"
#include "system/reset.h"
#include "system/system.h"

#define TYPE_HAYES_MODEM "hayes-modem"
OBJECT_DECLARE_SIMPLE_TYPE(HayesModemState, HAYES_MODEM)

#define TYPE_CHARDEV_HAYES_MODEM "chardev-hayes-modem"
OBJECT_DECLARE_SIMPLE_TYPE(HayesModemChardev, CHARDEV_HAYES_MODEM)

#define HAYES_NETWORK        "10.0.3.0/24"
#define HAYES_GUEST_IP       0x0a00030f  /* 10.0.3.15 */
#define HAYES_HOST_IP        0x0a000302  /* 10.0.3.2  */
#define HAYES_DNS_IP         0x0a000303  /* 10.0.3.3  */

#define HAYES_MRU            1500
#define HAYES_RX_SIZE        4096
#define HAYES_OUT_SIZE       32768

/* PPP protocol numbers */
#define PPP_PROTO_IPV4       0x0021
#define PPP_PROTO_IPV6       0x0057
#define PPP_PROTO_LCP        0xc021
#define PPP_PROTO_IPCP       0x8021
#define PPP_PROTO_CCP        0x80fd

/* LCP/IPCP/CCP codes */
#define PPP_CONF_REQ         1
#define PPP_CONF_ACK         2
#define PPP_CONF_NAK         3
#define PPP_CONF_REJ         4
#define PPP_TERM_REQ         5
#define PPP_TERM_ACK         6
#define PPP_CODE_REJ         7
#define PPP_PROTO_REJ        8
#define PPP_ECHO_REQ         9
#define PPP_ECHO_REP         10
#define PPP_DISCARD_REQ      11

#define PPP_OPT_MRU          1
#define PPP_OPT_ACCM         2
#define PPP_OPT_AUTH         3
#define PPP_OPT_QUALITY      4
#define PPP_OPT_MAGIC        5
#define PPP_OPT_PFC          7
#define PPP_OPT_ACFC         8
#define PPP_OPT_IP_ADDR      3
#define PPP_OPT_IP_DNS1      129
#define PPP_OPT_IP_DNS2      130
#define PPP_OPT_IP_NBNS1     131
#define PPP_OPT_IP_NBNS2     132
#define PPP_OPT_IP_COMPRESS  2

static const uint8_t hayes_guest_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x03, 0x0f };

struct HayesModemState {
    ISADevice parent_obj;

    char *attach;
    bool debug;
    uint32_t index;
    Chardev *chr;
};

struct HayesModemChardev {
    Chardev parent;
    HayesModemState *dev;

    /* guest output FIFO */
    Fifo8 out;
    bool flushing;
    bool fe_open;

    /* modem command state */
    bool echo;
    bool quiet;
    bool verbose;
    char cmd[128];
    unsigned cmd_len;
    int plus_count;

    bool connected;
    bool data_mode;
    bool await_ato;
    bool dtr;
    bool dtr_seen;
    bool dial_pending;
    bool dial_ok;
    bool dial_voice;
    uint8_t regs[100];

    bool debug;

    QEMUTimer *dial_timer;
    QEMUTimer *lcp_timer;
    QEMUTimer *ipcp_timer;

    /* private slirp backend */
    NetClientState *nc;

    /* PPP receive framer */
    uint8_t rx[HAYES_RX_SIZE];
    unsigned rx_len;
    bool rx_escape;
    bool rx_drop;

    /* PPP negotiation */
    bool lcp_sent;
    bool lcp_ours_acked;
    bool lcp_peer_acked;
    bool lcp_up;
    int lcp_retries;
    uint8_t lcp_id;
    uint8_t lcp_req_id;
    uint32_t magic;
    uint32_t peer_magic;
    uint16_t peer_mru;
    uint8_t peer_accm[4];

    bool ipcp_sent;
    bool ipcp_ours_acked;
    bool ipcp_peer_acked;
    bool ipcp_up;
    int ipcp_retries;
    uint8_t ipcp_id;
    uint8_t ipcp_req_id;
    uint32_t our_ip;
    uint32_t peer_ip;
};

typedef struct HayesModemNc {
    NetClientState nc;
    HayesModemChardev *d;
} HayesModemNc;

static void hayes_flush(HayesModemChardev *d);
static void hayes_disconnect(HayesModemChardev *d, bool notify);
static void hayes_connect(HayesModemChardev *d);
static void lcp_start(HayesModemChardev *d);
static void ipcp_start(HayesModemChardev *d);

/* ------------------------------------------------------------------ */
/* helpers                                                             */

static void hayes_log(HayesModemChardev *d, const char *fmt, ...)
    G_GNUC_PRINTF(2, 3);

static void hayes_log(HayesModemChardev *d, const char *fmt, ...)
{
    va_list ap;
    char buf[256];

    if (!d->debug) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    warn_report("hayes-modem: %s", buf);
}

static void hayes_out(HayesModemChardev *d, const void *buf, size_t len)
{
    if (len > fifo8_num_free(&d->out)) {
        hayes_log(d, "output overrun, dropping %zu bytes", len);
        return;
    }
    fifo8_push_all(&d->out, buf, len);
    hayes_flush(d);
}

static void hayes_puts(HayesModemChardev *d, const char *str)
{
    hayes_out(d, str, strlen(str));
}

static void hayes_result(HayesModemChardev *d, int num, const char *text)
{
    char buf[96];

    if (d->quiet) {
        return;
    }
    if (d->verbose) {
        snprintf(buf, sizeof(buf), "\r\n%s\r\n", text);
    } else {
        snprintf(buf, sizeof(buf), "%d\r", num);
    }
    hayes_out(d, buf, strlen(buf));
}

static void hayes_ok(HayesModemChardev *d)
{
    hayes_result(d, 0, "OK");
}

static void hayes_error(HayesModemChardev *d)
{
    hayes_result(d, 4, "ERROR");
}

static void hayes_no_carrier(HayesModemChardev *d)
{
    hayes_result(d, 3, "NO CARRIER");
}

static void hayes_flush(HayesModemChardev *d)
{
    Chardev *chr = CHARDEV(d);
    uint8_t buf[256];

    if (d->flushing) {
        return;
    }
    d->flushing = true;
    while (!fifo8_is_empty(&d->out)) {
        int can = qemu_chr_be_can_write(chr);
        uint32_t n = fifo8_num_used(&d->out);

        if (can <= 0) {
            break;
        }
        if (n > (uint32_t)can) {
            n = can;
        }
        if (n > sizeof(buf)) {
            n = sizeof(buf);
        }
        n = fifo8_pop_buf(&d->out, buf, n);
        qemu_chr_be_write(chr, buf, n);
    }
    d->flushing = false;
}

static void ip4_put(uint8_t *p, uint32_t addr)
{
    p[0] = addr >> 24;
    p[1] = addr >> 16;
    p[2] = addr >> 8;
    p[3] = addr;
}

static uint32_t ip4_get(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

/* ------------------------------------------------------------------ */
/* PPP framing                                                         */

static uint16_t ppp_fcs16(const uint8_t *data, size_t len)
{
    uint16_t fcs = 0xffff;
    size_t i;
    int bit;

    for (i = 0; i < len; i++) {
        fcs ^= data[i];
        for (bit = 0; bit < 8; bit++) {
            fcs = (fcs & 1) ? (fcs >> 1) ^ 0x8408 : fcs >> 1;
        }
    }
    return ~fcs;
}

static void ppp_send_packet(HayesModemChardev *d, uint16_t proto,
                            const uint8_t *payload, size_t len)
{
    uint8_t *raw, *out;
    size_t rawlen, i, o = 0;
    uint16_t fcs;

    if (!d->connected || !d->data_mode) {
        return;
    }
    if (len > 1600) {
        hayes_log(d, "PPP frame too large (%zu)", len);
        return;
    }

    rawlen = 4 + len;
    raw = g_malloc(rawlen + 2);
    raw[0] = 0xff;
    raw[1] = 0x03;
    raw[2] = proto >> 8;
    raw[3] = proto & 0xff;
    memcpy(raw + 4, payload, len);
    fcs = ppp_fcs16(raw, rawlen);
    raw[rawlen] = fcs & 0xff;
    raw[rawlen + 1] = fcs >> 8;
    rawlen += 2;

    out = g_malloc(2 + rawlen * 2);
    out[o++] = 0x7e;
    for (i = 0; i < rawlen; i++) {
        uint8_t b = raw[i];

        if (b < 0x20 || b == 0x7d || b == 0x7e) {
            out[o++] = 0x7d;
            out[o++] = b ^ 0x20;
        } else {
            out[o++] = b;
        }
    }
    out[o++] = 0x7e;

    hayes_out(d, out, o);
    g_free(out);
    g_free(raw);
}

static void ppp_send_ctrl(HayesModemChardev *d, uint16_t proto, uint8_t code,
                          uint8_t id, const uint8_t *data, size_t len)
{
    uint8_t buf[2 + 1600];

    if (len + 4 > sizeof(buf)) {
        return;
    }
    buf[0] = code;
    buf[1] = id;
    buf[2] = (len + 4) >> 8;
    buf[3] = (len + 4) & 0xff;
    if (len) {
        memcpy(buf + 4, data, len);
    }
    ppp_send_packet(d, proto, buf, len + 4);
}

static void opt_add(uint8_t *buf, size_t *len, uint8_t type,
                    const void *val, uint8_t vlen)
{
    buf[*len] = type;
    buf[*len + 1] = vlen + 2;
    if (vlen) {
        memcpy(buf + *len + 2, val, vlen);
    }
    *len += vlen + 2;
}

/* ------------------------------------------------------------------ */
/* slirp plumbing                                                      */

static void hayes_arp_announce(HayesModemChardev *d, uint32_t guest_ip)
{
    uint8_t pkt[42];

    if (!d->nc) {
        return;
    }
    memset(pkt, 0, sizeof(pkt));
    memset(pkt, 0xff, 6);               /* Ethernet destination: broadcast */
    memcpy(pkt + 6, hayes_guest_mac, 6);
    pkt[12] = 0x08;
    pkt[13] = 0x06;                     /* ARP */
    pkt[14] = 0x00;
    pkt[15] = 0x01;                     /* Ethernet */
    pkt[16] = 0x08;
    pkt[17] = 0x00;                     /* IPv4 */
    pkt[18] = 6;
    pkt[19] = 4;
    pkt[20] = 0x00;
    pkt[21] = 0x01;                     /* request */
    memcpy(pkt + 22, hayes_guest_mac, 6);
    ip4_put(pkt + 28, guest_ip);        /* sender IP */
    /* target hardware address stays zero */
    ip4_put(pkt + 38, guest_ip);        /* target IP == sender: gratuitous */

    qemu_send_packet(d->nc, pkt, sizeof(pkt));
    hayes_log(d, "announced %u.%u.%u.%u to slirp",
              pkt[28], pkt[29], pkt[30], pkt[31]);
}

static ssize_t hayes_net_receive(NetClientState *nc, const uint8_t *buf,
                                 size_t size)
{
    HayesModemNc *fe = container_of(nc, HayesModemNc, nc);
    HayesModemChardev *d = fe->d;
    uint16_t ethertype;

    if (size < 14) {
        return size;
    }
    ethertype = ((uint16_t)buf[12] << 8) | buf[13];
    if (!d->ipcp_up) {
        return size;
    }
    if (ethertype == 0x0800) {
        ppp_send_packet(d, PPP_PROTO_IPV4, buf + 14, size - 14);
    } else if (ethertype == 0x86dd) {
        ppp_send_packet(d, PPP_PROTO_IPV6, buf + 14, size - 14);
    } else {
        hayes_log(d, "dropping slirp ethertype 0x%04x", ethertype);
    }
    return size;
}

static NetClientInfo hayes_net_info = {
    .type = NET_CLIENT_DRIVER_NONE,
    .size = sizeof(HayesModemNc),
    .receive = hayes_net_receive,
};

static void ppp_input_ip(HayesModemChardev *d, const uint8_t *ip, size_t len)
{
    uint8_t frame[14 + 1600];

    if (!d->nc) {
        return;
    }
    if (len > 1600) {
        hayes_log(d, "guest IP packet too large (%zu)", len);
        return;
    }
    memset(frame, 0xff, 6);
    memcpy(frame + 6, hayes_guest_mac, 6);
    frame[12] = 0x08;
    frame[13] = 0x00;
    memcpy(frame + 14, ip, len);
    qemu_send_packet(d->nc, frame, 14 + len);
}

/* ------------------------------------------------------------------ */
/* LCP                                                                 */

static void lcp_send(HayesModemChardev *d, uint8_t code, uint8_t id,
                     const uint8_t *data, size_t len)
{
    ppp_send_ctrl(d, PPP_PROTO_LCP, code, id, data, len);
}

static void lcp_check_up(HayesModemChardev *d)
{
    if (!d->lcp_up && d->lcp_ours_acked && d->lcp_peer_acked) {
        d->lcp_up = true;
        hayes_log(d, "LCP up");
        ipcp_start(d);
    }
}

static void lcp_send_confreq(HayesModemChardev *d)
{
    uint8_t opt[32];
    size_t n = 0;
    uint8_t mru[2] = { HAYES_MRU >> 8, HAYES_MRU & 0xff };
    uint8_t magic[4];

    opt_add(opt, &n, PPP_OPT_MRU, mru, sizeof(mru));
    ip4_put(magic, d->magic);
    opt_add(opt, &n, PPP_OPT_MAGIC, magic, sizeof(magic));

    d->lcp_id++;
    d->lcp_req_id = d->lcp_id;
    lcp_send(d, PPP_CONF_REQ, d->lcp_id, opt, n);
    hayes_log(d, "LCP tx ConfReq id=%u", d->lcp_id);
    d->lcp_sent = true;
    d->lcp_ours_acked = false;
    timer_mod_ns(d->lcp_timer,
              qemu_clock_get_ns(QEMU_CLOCK_REALTIME) + 3000 * 1000000LL);
}

static void lcp_start(HayesModemChardev *d)
{
    d->lcp_retries = 0;
    lcp_send_confreq(d);
}

static void lcp_handle_req(HayesModemChardev *d, uint8_t id,
                           const uint8_t *opts, size_t len)
{
    uint8_t rej[256], nak[256];
    size_t rejlen = 0, naklen = 0, i = 0;

    while (i + 2 <= len) {
        uint8_t type = opts[i];
        uint8_t olen = opts[i + 1];

        if (olen < 2 || i + olen > len) {
            break;
        }
        switch (type) {
        case PPP_OPT_MRU:
            if (olen == 4) {
                uint16_t mru = ((uint16_t)opts[i + 2] << 8) | opts[i + 3];

                if (mru < 576) {
                    uint8_t v[2] = { HAYES_MRU >> 8, HAYES_MRU & 0xff };

                    opt_add(nak, &naklen, PPP_OPT_MRU, v, sizeof(v));
                } else {
                    d->peer_mru = MIN(mru, HAYES_MRU);
                }
            } else {
                opt_add(rej, &rejlen, type, opts + i + 2, olen - 2);
            }
            break;
        case PPP_OPT_ACCM:
            if (olen == 6) {
                memcpy(d->peer_accm, opts + i + 2, 4);
            } else {
                opt_add(rej, &rejlen, type, opts + i + 2, olen - 2);
            }
            break;
        case PPP_OPT_MAGIC:
            if (olen == 6) {
                uint32_t m = ip4_get(opts + i + 2);

                if (m == d->magic) {
                    uint8_t v[4];

                    ip4_put(v, d->magic ^ 0x01010101);
                    opt_add(nak, &naklen, PPP_OPT_MAGIC, v, sizeof(v));
                } else {
                    d->peer_magic = m;
                }
            } else {
                opt_add(rej, &rejlen, type, opts + i + 2, olen - 2);
            }
            break;
        default:
            opt_add(rej, &rejlen, type, opts + i + 2, olen - 2);
            break;
        }
        i += olen;
    }

    if (rejlen) {
        hayes_log(d, "LCP rejecting option(s)");
        lcp_send(d, PPP_CONF_REJ, id, rej, rejlen);
        return;
    }
    if (naklen) {
        hayes_log(d, "LCP naking option(s)");
        lcp_send(d, PPP_CONF_NAK, id, nak, naklen);
        return;
    }
    lcp_send(d, PPP_CONF_ACK, id, opts, len);
    if (!d->lcp_peer_acked) {
        d->lcp_peer_acked = true;
        lcp_check_up(d);
    }
}

static void lcp_handle_nak(HayesModemChardev *d, const uint8_t *opts,
                           size_t len)
{
    size_t i = 0;

    while (i + 2 <= len) {
        uint8_t type = opts[i];
        uint8_t olen = opts[i + 1];

        if (olen < 2 || i + olen > len) {
            break;
        }
        if (type == PPP_OPT_MRU && olen == 4) {
            uint16_t mru = ((uint16_t)opts[i + 2] << 8) | opts[i + 3];

            if (mru >= 576) {
                d->peer_mru = MIN(mru, HAYES_MRU);
            }
        } else if (type == PPP_OPT_MAGIC && olen == 6) {
            uint32_t m = ip4_get(opts + i + 2);

            if (m) {
                d->magic = m;
            }
        }
        i += olen;
    }
}

static void lcp_input(HayesModemChardev *d, const uint8_t *p, size_t len)
{
    uint8_t code, id;
    uint16_t plen;
    const uint8_t *data;
    size_t dlen;

    if (len < 4) {
        return;
    }
    code = p[0];
    id = p[1];
    plen = ((uint16_t)p[2] << 8) | p[3];
    if (plen < 4 || plen > len) {
        plen = len;
    }
    data = p + 4;
    dlen = plen - 4;

    if (!d->lcp_sent) {
        lcp_start(d);
    } else if (!d->lcp_ours_acked && !timer_pending(d->lcp_timer)) {
        /*
         * We gave up retransmitting before the peer started listening (it
         * usually takes the dialing program a moment to hand the line to
         * pppd).  The peer is clearly alive now, so try again.
         */
        d->lcp_retries = 0;
        lcp_send_confreq(d);
    }
    hayes_log(d, "LCP code %u id %u len %zu", code, id, dlen);

    switch (code) {
    case PPP_CONF_REQ:
        lcp_handle_req(d, id, data, dlen);
        break;
    case PPP_CONF_ACK:
        if (!d->lcp_ours_acked && id == d->lcp_req_id) {
            d->lcp_ours_acked = true;
            timer_del(d->lcp_timer);
            lcp_check_up(d);
        }
        break;
    case PPP_CONF_NAK:
        lcp_handle_nak(d, data, dlen);
        lcp_send_confreq(d);
        break;
    case PPP_CONF_REJ:
        lcp_send_confreq(d);
        break;
    case PPP_TERM_REQ:
        lcp_send(d, PPP_TERM_ACK, id, NULL, 0);
        hayes_disconnect(d, false);
        break;
    case PPP_ECHO_REQ: {
        uint8_t buf[256];
        size_t n = 4;

        ip4_put(buf, d->magic);
        if (dlen > 4) {
            n += MIN(dlen - 4, sizeof(buf) - 4);
            memcpy(buf + 4, data + 4, n - 4);
        }
        lcp_send(d, PPP_ECHO_REP, id, buf, n);
        break;
    }
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* IPCP                                                                */

static void ipcp_send(HayesModemChardev *d, uint8_t code, uint8_t id,
                      const uint8_t *data, size_t len)
{
    ppp_send_ctrl(d, PPP_PROTO_IPCP, code, id, data, len);
}

static void ipcp_check_up(HayesModemChardev *d)
{
    if (!d->ipcp_up && d->lcp_up && d->ipcp_ours_acked && d->ipcp_peer_acked) {
        d->ipcp_up = true;
        timer_del(d->ipcp_timer);
        hayes_log(d, "IPCP up, guest %08x", d->peer_ip);
        hayes_arp_announce(d, d->peer_ip);
    }
}

static void ipcp_send_confreq(HayesModemChardev *d)
{
    uint8_t opt[16];
    size_t n = 0;
    uint8_t addr[4];

    ip4_put(addr, d->our_ip);
    opt_add(opt, &n, PPP_OPT_IP_ADDR, addr, sizeof(addr));

    d->ipcp_id++;
    d->ipcp_req_id = d->ipcp_id;
    ipcp_send(d, PPP_CONF_REQ, d->ipcp_id, opt, n);
    d->ipcp_sent = true;
    d->ipcp_ours_acked = false;
    timer_mod_ns(d->ipcp_timer,
              qemu_clock_get_ns(QEMU_CLOCK_REALTIME) + 3000 * 1000000LL);
}

static void ipcp_start(HayesModemChardev *d)
{
    d->ipcp_retries = 0;
    d->our_ip = HAYES_HOST_IP;
    ipcp_send_confreq(d);
}

static void ipcp_handle_req(HayesModemChardev *d, uint8_t id,
                            const uint8_t *opts, size_t len)
{
    uint8_t rej[256], nak[256];
    size_t rejlen = 0, naklen = 0, i = 0;
    bool seen_ip = false;
    uint32_t req_ip = 0;

    while (i + 2 <= len) {
        uint8_t type = opts[i];
        uint8_t olen = opts[i + 1];

        if (olen < 2 || i + olen > len) {
            break;
        }
        switch (type) {
        case PPP_OPT_IP_COMPRESS:
            opt_add(rej, &rejlen, type, opts + i + 2, olen - 2);
            break;
        case PPP_OPT_IP_ADDR:
            if (olen == 6) {
                req_ip = ip4_get(opts + i + 2);
                seen_ip = true;
                if (req_ip != HAYES_GUEST_IP) {
                    uint8_t v[4];

                    ip4_put(v, HAYES_GUEST_IP);
                    opt_add(nak, &naklen, PPP_OPT_IP_ADDR, v, sizeof(v));
                }
            } else {
                opt_add(rej, &rejlen, type, opts + i + 2, olen - 2);
            }
            break;
        case PPP_OPT_IP_DNS1:
        case PPP_OPT_IP_DNS2:
            if (olen == 6) {
                uint32_t v = ip4_get(opts + i + 2);

                if (v != HAYES_DNS_IP) {
                    uint8_t a[4];

                    ip4_put(a, HAYES_DNS_IP);
                    opt_add(nak, &naklen, type, a, sizeof(a));
                }
            } else {
                opt_add(rej, &rejlen, type, opts + i + 2, olen - 2);
            }
            break;
        case PPP_OPT_IP_NBNS1:
        case PPP_OPT_IP_NBNS2:
            opt_add(rej, &rejlen, type, opts + i + 2, olen - 2);
            break;
        default:
            opt_add(rej, &rejlen, type, opts + i + 2, olen - 2);
            break;
        }
        i += olen;
    }

    if (rejlen) {
        hayes_log(d, "IPCP rejecting option(s)");
        ipcp_send(d, PPP_CONF_REJ, id, rej, rejlen);
        return;
    }
    if (!seen_ip) {
        uint8_t v[4];

        ip4_put(v, HAYES_GUEST_IP);
        opt_add(nak, &naklen, PPP_OPT_IP_ADDR, v, sizeof(v));
    }
    if (naklen) {
        hayes_log(d, "IPCP naking option(s)");
        ipcp_send(d, PPP_CONF_NAK, id, nak, naklen);
        return;
    }
    d->peer_ip = req_ip;
    ipcp_send(d, PPP_CONF_ACK, id, opts, len);
    if (!d->ipcp_peer_acked) {
        d->ipcp_peer_acked = true;
        ipcp_check_up(d);
    }
}

static void ipcp_input(HayesModemChardev *d, const uint8_t *p, size_t len)
{
    uint8_t code, id;
    uint16_t plen;
    const uint8_t *data;
    size_t dlen;

    if (len < 4) {
        return;
    }
    code = p[0];
    id = p[1];
    plen = ((uint16_t)p[2] << 8) | p[3];
    if (plen < 4 || plen > len) {
        plen = len;
    }
    data = p + 4;
    dlen = plen - 4;
    hayes_log(d, "IPCP code %u id %u len %zu", code, id, dlen);

    switch (code) {
    case PPP_CONF_REQ:
        ipcp_handle_req(d, id, data, dlen);
        break;
    case PPP_CONF_ACK:
        if (!d->ipcp_ours_acked && id == d->ipcp_req_id) {
            d->ipcp_ours_acked = true;
            timer_del(d->ipcp_timer);
            ipcp_check_up(d);
        }
        break;
    case PPP_CONF_NAK: {
        size_t i = 0;

        while (i + 2 <= dlen) {
            uint8_t type = data[i];
            uint8_t olen = data[i + 1];

            if (olen < 2 || i + olen > dlen) {
                break;
            }
            if (type == PPP_OPT_IP_ADDR && olen == 6) {
                uint32_t v = ip4_get(data + i + 2);

                if (v) {
                    d->our_ip = v;
                }
            }
            i += olen;
        }
        ipcp_send_confreq(d);
        break;
    }
    case PPP_CONF_REJ:
        ipcp_send_confreq(d);
        break;
    case PPP_TERM_REQ:
        ipcp_send(d, PPP_TERM_ACK, id, NULL, 0);
        hayes_disconnect(d, false);
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* CCP: we simply refuse compression                                   */

static void ccp_input(HayesModemChardev *d, const uint8_t *p, size_t len)
{
    uint8_t code, id;

    if (len < 4) {
        return;
    }
    code = p[0];
    id = p[1];
    if (code == PPP_CONF_REQ) {
        uint16_t plen = ((uint16_t)p[2] << 8) | p[3];

        if (plen > len) {
            plen = len;
        }
        if (plen > 4) {
            ppp_send_ctrl(d, PPP_PROTO_CCP, PPP_CONF_REJ, id,
                          p + 4, plen - 4);
        } else {
            ppp_send_ctrl(d, PPP_PROTO_CCP, PPP_CONF_ACK, id, NULL, 0);
        }
    } else if (code == PPP_TERM_REQ) {
        ppp_send_ctrl(d, PPP_PROTO_CCP, PPP_TERM_ACK, id, NULL, 0);
    }
}

/* ------------------------------------------------------------------ */
/* PPP receive                                                         */

static void ppp_rx_frame(HayesModemChardev *d, const uint8_t *f, size_t len)
{
    const uint8_t *p = f;
    size_t n = len;
    uint16_t proto;

    if (len < 4) {
        return;
    }
    if (ppp_fcs16(f, len) != 0x0f47) {   /* ~PPPGOODFCS16 (0xf0b8) */
        hayes_log(d, "bad PPP FCS (len %zu)", len);
        return;
    }
    n -= 2;                             /* strip FCS */
    if (n >= 2 && p[0] == 0xff && p[1] == 0x03) {
        p += 2;
        n -= 2;
    }
    if (n < 2) {
        return;
    }
    proto = ((uint16_t)p[0] << 8) | p[1];
    p += 2;
    n -= 2;

    switch (proto) {
    case PPP_PROTO_LCP:
        lcp_input(d, p, n);
        break;
    case PPP_PROTO_IPCP:
        ipcp_input(d, p, n);
        break;
    case PPP_PROTO_CCP:
        ccp_input(d, p, n);
        break;
    case PPP_PROTO_IPV4:
        if (d->ipcp_up) {
            ppp_input_ip(d, p, n);
        }
        break;
    case PPP_PROTO_IPV6:
        break;
    default:
        /*
         * 0x0000-0x3fff are "transported" protocols (plain payload); they
         * belong to the guest and must be silently discarded.  Anything in
         * the NCP or link-control ranges that we do not implement gets a
         * Protocol-Reject.
         */
        if (proto < 0x4000) {
            break;
        }
        hayes_log(d, "protocol reject 0x%04x", proto);
        {
            uint8_t r[2 + 1600];

            r[0] = proto >> 8;
            r[1] = proto & 0xff;
            if (n > sizeof(r) - 2) {
                n = sizeof(r) - 2;
            }
            memcpy(r + 2, p, n);
            ppp_send_ctrl(d, PPP_PROTO_LCP, PPP_PROTO_REJ, 0, r, n + 2);
        }
        break;
    }
}

static void ppp_rx_byte(HayesModemChardev *d, uint8_t b)
{
    if (b == 0x7e) {
        if (!d->rx_drop && d->rx_len >= 4) {
            ppp_rx_frame(d, d->rx, d->rx_len);
        }
        d->rx_len = 0;
        d->rx_escape = false;
        d->rx_drop = false;
        return;
    }
    if (d->rx_drop) {
        return;
    }
    if (d->rx_escape) {
        b ^= 0x20;
        d->rx_escape = false;
    } else if (b == 0x7d) {
        d->rx_escape = true;
        return;
    }
    if (d->rx_len >= sizeof(d->rx)) {
        d->rx_drop = true;
        d->rx_len = 0;
        return;
    }
    d->rx[d->rx_len++] = b;
}

/* ------------------------------------------------------------------ */
/* modem state machine                                                 */

static void ppp_reset(HayesModemChardev *d)
{
    timer_del(d->lcp_timer);
    timer_del(d->ipcp_timer);

    d->rx_len = 0;
    d->rx_escape = false;
    d->rx_drop = false;
    d->plus_count = 0;

    d->lcp_sent = false;
    d->lcp_ours_acked = false;
    d->lcp_peer_acked = false;
    d->lcp_up = false;
    d->lcp_retries = 0;
    d->peer_magic = 0;
    d->peer_mru = HAYES_MRU;
    memset(d->peer_accm, 0, sizeof(d->peer_accm));

    d->ipcp_sent = false;
    d->ipcp_ours_acked = false;
    d->ipcp_peer_acked = false;
    d->ipcp_up = false;
    d->ipcp_retries = 0;
    d->our_ip = HAYES_HOST_IP;
    d->peer_ip = HAYES_GUEST_IP;
}

static void hayes_connect(HayesModemChardev *d)
{
    d->connected = true;
    d->data_mode = true;
    d->await_ato = false;
    d->dial_pending = false;
    ppp_reset(d);
    d->magic = 0x4b543630 ^ (d->dev ? d->dev->index : 0);

    hayes_log(d, "CONNECT");
    hayes_result(d, 1, "CONNECT 33600");

    /*
     * The modem stays silent until the peer opens the PPP session: right
     * after CONNECT the dialing program still owns the line and whatever we
     * send now would be thrown away.  The first LCP Configure-Request from
     * the peer (see lcp_input()) kicks off our side of the negotiation.
     */
}

static void hayes_disconnect(HayesModemChardev *d, bool notify)
{
    bool was = d->connected;

    d->connected = false;
    d->data_mode = false;
    d->await_ato = false;
    d->dial_pending = false;
    timer_del(d->dial_timer);
    ppp_reset(d);

    if (was) {
        hayes_log(d, "disconnect");
    }
    if (was && notify) {
        hayes_no_carrier(d);
    }
}

static void lcp_timer_cb(void *opaque)
{
    HayesModemChardev *d = opaque;

    if (!d->connected) {
        return;
    }
    if (!d->lcp_sent) {
        lcp_start(d);
        return;
    }
    if (!d->lcp_ours_acked) {
        if (d->lcp_retries++ >= 10) {
            hayes_log(d, "giving up on LCP");
            return;
        }
        lcp_send_confreq(d);
    }
}

static void ipcp_timer_cb(void *opaque)
{
    HayesModemChardev *d = opaque;

    if (!d->connected || !d->lcp_up) {
        return;
    }
    if (!d->ipcp_sent) {
        ipcp_start(d);
        return;
    }
    if (!d->ipcp_ours_acked) {
        if (d->ipcp_retries++ >= 10) {
            hayes_log(d, "giving up on IPCP");
            return;
        }
        ipcp_send_confreq(d);
    }
}

static void dial_timer_cb(void *opaque)
{
    HayesModemChardev *d = opaque;

    d->dial_pending = false;
    if (!d->dial_ok) {
        hayes_log(d, "dial failed");
        hayes_no_carrier(d);
        return;
    }
    if (d->dial_voice) {
        d->await_ato = true;
        hayes_ok(d);
        return;
    }
    hayes_connect(d);
}

static void hayes_do_dial(HayesModemChardev *d, const char *args)
{
    bool any_zero = false;
    bool ok = true;
    bool voice = false;
    const char *p;

    for (p = args; *p; p++) {
        char c = *p;

        if (c == 'T' || c == 't' || c == 'P' || c == 'p') {
            continue;                   /* tone/pulse modifiers */
        }
        if (c == ' ' || c == '-' || c == '(' || c == ')' || c == ',' ||
            c == '.') {
            continue;
        }
        if (c == ';') {
            voice = true;
            continue;
        }
        if (c == '0') {
            any_zero = true;
            continue;
        }
        ok = false;
        break;
    }

    d->dial_ok = ok && any_zero;
    d->dial_voice = voice;
    d->dial_pending = true;
    hayes_log(d, "dial \"%s\" -> %s", args,
              d->dial_ok ? (voice ? "ok/voice" : "connect") : "no carrier");
    timer_mod_ns(d->dial_timer,
              qemu_clock_get_ns(QEMU_CLOCK_REALTIME) + 400 * 1000000LL);
}

static void hayes_at_line(HayesModemChardev *d)
{
    char line[sizeof(d->cmd)];
    char *p;
    bool replied = false;

    memcpy(line, d->cmd, d->cmd_len);
    line[d->cmd_len] = 0;
    d->cmd_len = 0;

    p = line;
    while (*p == ' ') {
        p++;
    }
    if (!*p) {
        return;
    }
    hayes_log(d, "AT line \"%s\"", p);

    if (g_ascii_toupper(p[0]) == 'A' && g_ascii_toupper(p[1]) == 'T') {
        p += 2;
    } else if (g_ascii_toupper(p[0]) == 'A' && p[1] == '/') {
        hayes_ok(d);
        return;
    } else {
        /* Ignore stray lines that are not AT commands. */
        return;
    }

    while (*p) {
        char c;

        while (*p == ' ') {
            p++;
        }
        if (!*p) {
            break;
        }
        c = g_ascii_toupper(*p++);
        switch (c) {
        case 'D':
            hayes_do_dial(d, p);
            return;
        case 'A':
            /* no incoming call to answer */
            hayes_no_carrier(d);
            replied = true;
            break;
        case 'H':
            hayes_disconnect(d, false);
            break;
        case 'O':
            if (d->await_ato || (d->connected && !d->data_mode)) {
                d->data_mode = true;
                d->await_ato = false;
                hayes_result(d, 1, "CONNECT 33600");
                replied = true;
            } else if (!d->connected) {
                hayes_no_carrier(d);
                replied = true;
            }
            break;
        case 'Z':
            d->echo = true;
            d->quiet = false;
            d->verbose = true;
            memset(d->regs, 0, sizeof(d->regs));
            if (d->connected) {
                hayes_disconnect(d, false);
            }
            break;
        case 'E':
            d->echo = (*p != '0');
            if (*p) {
                p++;
            }
            break;
        case 'Q':
            d->quiet = (*p == '1');
            if (*p) {
                p++;
            }
            break;
        case 'V':
            d->verbose = (*p != '0');
            if (*p) {
                p++;
            }
            break;
        case 'S': {
            int reg = 0;
            int val = 0;
            bool have_reg = false;

            while (g_ascii_isdigit(*p)) {
                reg = reg * 10 + (*p - '0');
                p++;
                have_reg = true;
            }
            if (!have_reg || reg < 0 || reg >= (int)sizeof(d->regs)) {
                hayes_error(d);
                replied = true;
                break;
            }
            if (*p == '=') {
                p++;
                while (g_ascii_isdigit(*p)) {
                    val = val * 10 + (*p - '0');
                    p++;
                }
                d->regs[reg] = val & 0xff;
            } else if (*p == '?') {
                char nbuf[16];

                p++;
                snprintf(nbuf, sizeof(nbuf), "\r\n%03d\r\n", d->regs[reg]);
                hayes_puts(d, nbuf);
            } else {
                d->regs[reg] = 0;
            }
            break;
        }
        case 'I':
            /* informational: swallow the rest of the line */
            p += strlen(p);
            break;
        case '&':
            /* &F, &C1, &D2, &K3, &V, &W, &S, &Y ... */
            if (*p) {
                p++;
            }
            while (g_ascii_isdigit(*p)) {
                p++;
            }
            break;
        case '\\':
            if (*p) {
                p++;
            }
            while (g_ascii_isdigit(*p)) {
                p++;
            }
            break;
        case '+':
        case '*':
        case '%':
            /* vendor/extension command: ignore its arguments */
            p += strlen(p);
            break;
        case 'B':
        case 'L':
        case 'M':
        case 'N':
        case 'W':
        case 'X':
        case 'Y':
            while (g_ascii_isdigit(*p)) {
                p++;
            }
            break;
        case ';':
            break;
        default:
            /* Unknown command: be permissive and stop parsing. */
            p += strlen(p);
            break;
        }
    }

    if (!replied) {
        hayes_ok(d);
    }
}

static void hayes_rx_byte(HayesModemChardev *d, uint8_t b)
{
    if (d->data_mode) {
        /*
         * The escape sequence is only meaningful at a frame boundary.  A PPP
         * frame always begins with 0x7e, so a '+' there cannot be data.
         */
        if (b == '+' && d->rx_len == 0 && !d->rx_escape) {
            if (++d->plus_count >= 3) {
                d->plus_count = 0;
                d->data_mode = false;
                hayes_log(d, "+++ escape");
                hayes_ok(d);
            }
            return;
        }
        d->plus_count = 0;
        ppp_rx_byte(d, b);
        return;
    }

    if (d->echo) {
        hayes_out(d, &b, 1);
    }
    if (b == '\r' || b == '\n') {
        if (d->cmd_len) {
            hayes_at_line(d);
        }
        return;
    }
    if (b == 0x08) {
        if (d->cmd_len) {
            d->cmd_len--;
        }
        return;
    }
    if (d->cmd_len < sizeof(d->cmd) - 1) {
        d->cmd[d->cmd_len++] = b;
    }
}

/* ------------------------------------------------------------------ */
/* chardev interface                                                   */

static bool hayes_chr_open(Chardev *chr, ChardevBackend *backend,
                           Error **errp)
{
    return true;
}

static int hayes_chr_write(Chardev *chr, const uint8_t *buf, int len)
{
    HayesModemChardev *d = CHARDEV_HAYES_MODEM(chr);
    int i;

    for (i = 0; i < len; i++) {
        hayes_rx_byte(d, buf[i]);
    }
    return len;
}

static void hayes_chr_accept_input(Chardev *chr)
{
    hayes_flush(CHARDEV_HAYES_MODEM(chr));
}

static void hayes_chr_set_fe_open(Chardev *chr, int fe_open)
{
    HayesModemChardev *d = CHARDEV_HAYES_MODEM(chr);

    d->fe_open = fe_open;
    if (fe_open) {
        hayes_flush(d);
    }
}

static int hayes_chr_ioctl(Chardev *chr, int cmd, void *arg)
{
    HayesModemChardev *d = CHARDEV_HAYES_MODEM(chr);

    switch (cmd) {
    case CHR_IOCTL_SERIAL_GET_TIOCM: {
        int flags = CHR_TIOCM_CTS | CHR_TIOCM_DSR;

        if (d->connected) {
            flags |= CHR_TIOCM_CAR;
        }
        *(int *)arg = flags;
        return 0;
    }
    case CHR_IOCTL_SERIAL_SET_TIOCM: {
        int flags = *(int *)arg;
        bool dtr = flags & CHR_TIOCM_DTR;

        if (d->dtr_seen && d->dtr && !dtr && d->connected) {
            hayes_log(d, "DTR dropped");
            hayes_disconnect(d, true);
        }
        d->dtr = dtr;
        d->dtr_seen = true;
        return 0;
    }
    case CHR_IOCTL_SERIAL_SET_BREAK:
    case CHR_IOCTL_SERIAL_SET_PARAMS:
        return 0;
    default:
        return -ENOTSUP;
    }
}

static void hayes_chr_instance_init(Object *obj)
{
    HayesModemChardev *d = CHARDEV_HAYES_MODEM(obj);

    fifo8_create(&d->out, HAYES_OUT_SIZE);
    d->echo = true;
    d->verbose = true;
    d->peer_mru = HAYES_MRU;
    d->our_ip = HAYES_HOST_IP;
    d->peer_ip = HAYES_GUEST_IP;
}

static void hayes_chr_finalize(Object *obj)
{
    HayesModemChardev *d = CHARDEV_HAYES_MODEM(obj);

    if (d->dial_timer) {
        timer_free(d->dial_timer);
    }
    if (d->lcp_timer) {
        timer_free(d->lcp_timer);
    }
    if (d->ipcp_timer) {
        timer_free(d->ipcp_timer);
    }
    fifo8_destroy(&d->out);
}

static void hayes_chr_class_init(ObjectClass *oc, const void *data)
{
    ChardevClass *cc = CHARDEV_CLASS(oc);

    cc->internal = true;
    cc->chr_open = hayes_chr_open;
    cc->chr_write = hayes_chr_write;
    cc->chr_accept_input = hayes_chr_accept_input;
    cc->chr_set_fe_open = hayes_chr_set_fe_open;
    cc->chr_ioctl = hayes_chr_ioctl;
}

static const TypeInfo hayes_chr_type_info = {
    .name = TYPE_CHARDEV_HAYES_MODEM,
    .parent = TYPE_CHARDEV,
    .instance_size = sizeof(HayesModemChardev),
    .instance_init = hayes_chr_instance_init,
    .instance_finalize = hayes_chr_finalize,
    .class_init = hayes_chr_class_init,
};

/* ------------------------------------------------------------------ */
/* device                                                              */

static bool hayes_modem_start(HayesModemChardev *d, Error **errp)
{
    Error *err = NULL;

    d->dial_timer = timer_new_ms(QEMU_CLOCK_REALTIME, dial_timer_cb, d);
    d->lcp_timer = timer_new_ms(QEMU_CLOCK_REALTIME, lcp_timer_cb, d);
    d->ipcp_timer = timer_new_ms(QEMU_CLOCK_REALTIME, ipcp_timer_cb, d);

#ifdef CONFIG_SLIRP
    {
        Netdev *netdev;
        HayesModemNc *fe;

        fe = (HayesModemNc *)qemu_new_net_client(&hayes_net_info, NULL,
                                                 "hayes-modem",
                                                 "hayes-modem");
        fe->d = d;
        d->nc = &fe->nc;

        netdev = g_new0(Netdev, 1);
        netdev->type = NET_CLIENT_DRIVER_USER;
        netdev->u.user.net = g_strdup(HAYES_NETWORK);
        if (net_init_slirp(netdev, "hayes-modem-net", d->nc, &err) < 0) {
            qapi_free_Netdev(netdev);
            error_propagate(errp, err);
            return false;
        }
        qapi_free_Netdev(netdev);
    }
#else
    error_setg(errp, "hayes-modem needs QEMU built with slirp support");
    return false;
#endif
    return true;
}

static void hayes_modem_reset(void *opaque)
{
    HayesModemChardev *d = opaque;

    timer_del(d->dial_timer);
    ppp_reset(d);
    d->connected = false;
    d->data_mode = false;
    d->await_ato = false;
    d->dial_pending = false;
    d->cmd_len = 0;
    d->plus_count = 0;
    d->echo = true;
    d->quiet = false;
    d->verbose = true;
    d->dtr = false;
    d->dtr_seen = false;
    fifo8_reset(&d->out);
}

static int hayes_parse_attach(const char *attach, Error **errp)
{
    const char *p = attach;
    long index;
    char *end;

    if (!p || !*p) {
        return 1;                       /* default: COM2 */
    }
    if (g_ascii_strncasecmp(p, "com", 3) == 0) {
        p += 3;
    }
    if (!g_ascii_isdigit(*p)) {
        error_setg(errp, "hayes-modem: invalid attach value '%s'", attach);
        return -1;
    }
    index = strtol(p, &end, 10);
    if (*end || index < 1 || index > MAX_ISA_SERIAL_PORTS) {
        error_setg(errp, "hayes-modem: invalid attach value '%s'", attach);
        return -1;
    }
    return index - 1;
}

static void hayes_modem_realize(DeviceState *dev, Error **errp)
{
    HayesModemState *s = HAYES_MODEM(dev);
    ISABus *bus = isa_bus_from_device(ISA_DEVICE(dev));
    HayesModemChardev *d;
    ISADevice *serial;
    g_autofree char *chr_id = NULL;
    Error *local_err = NULL;
    int index;

    index = hayes_parse_attach(s->attach, errp);
    if (index < 0) {
        return;
    }
    s->index = index;
    if (serial_hd(index)) {
        error_setg(errp, "hayes-modem: COM%d is already in use",
                   index + 1);
        return;
    }

    chr_id = g_strdup_printf("hayes-modem-com%d", index + 1);
    s->chr = qemu_chardev_new(chr_id, TYPE_CHARDEV_HAYES_MODEM, NULL, NULL,
                              errp);
    if (!s->chr) {
        return;
    }
    d = CHARDEV_HAYES_MODEM(s->chr);
    d->dev = s;
    d->debug = s->debug;

    if (!hayes_modem_start(d, errp)) {
        return;
    }
    qemu_register_reset(hayes_modem_reset, d);

    serial = isa_new(TYPE_ISA_SERIAL);
    qdev_prop_set_uint32(DEVICE(serial), "index", index);
    qdev_prop_set_chr(DEVICE(serial), "chardev", s->chr);
    if (!isa_realize_and_unref(serial, bus, &local_err)) {
        error_propagate(errp, local_err);
        return;
    }
}

static const Property hayes_modem_properties[] = {
    DEFINE_PROP_STRING("attach", HayesModemState, attach),
    DEFINE_PROP_BOOL("debug", HayesModemState, debug, false),
};

static void hayes_modem_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = hayes_modem_realize;
    device_class_set_props(dc, hayes_modem_properties);
    set_bit(DEVICE_CATEGORY_INPUT, dc->categories);
}

static const TypeInfo hayes_modem_type_info = {
    .name = TYPE_HAYES_MODEM,
    .parent = TYPE_ISA_DEVICE,
    .instance_size = sizeof(HayesModemState),
    .class_init = hayes_modem_class_init,
};

static void hayes_modem_register_types(void)
{
    type_register_static(&hayes_chr_type_info);
    type_register_static(&hayes_modem_type_info);
}

type_init(hayes_modem_register_types)
