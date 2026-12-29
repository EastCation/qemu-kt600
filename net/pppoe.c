/*
 * Experimental single-session PPPoE access concentrator.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "qemu/main-loop.h"
#include "qemu/timer.h"
#include "qapi/error.h"
#include "pppoe.h"

#define PPPOE_MTU 1492
#define ETH_DISC 0x8863
#define ETH_SESS 0x8864
#define PPP_IP   0x0021
#define PPP_IPCP 0x8021
#define PPP_LCP  0xc021
#define PPP_PAP  0xc023
#define ISP_IP   0x0a000202
#define GUEST_IP 0x0a00020f
#define DNS_IP   0x0a000203

static const uint8_t isp_mac[6] = { 0x52, 0x55, 0x0a, 0, 2, 2 };

struct PppoeState {
    PppoeSend to_guest;
    PppoeSend to_slirp;
    void *opaque;
    char *username;
    char *password;
    char *ac_name;
    char *service_name;
    uint8_t peer[6];
    uint16_t session;
    uint16_t serial;
    uint16_t peer_mru;
    uint8_t id;
    uint8_t lcp_id;
    uint8_t ipcp_id;
    uint8_t lcp[14];
    uint8_t ipcp[6];
    uint8_t peer_lcp[PPPOE_MTU];
    size_t peer_lcp_len;
    uint8_t peer_lcp_id;
    bool lcp_ack;
    bool peer_lcp_ack;
    bool authenticated;
    bool ipcp_started;
    bool ipcp_ack;
    bool peer_ipcp_ack;
    unsigned retries;
    QEMUTimer *timer;
    QEMUBH *arp_bh;
};

static bool lcp_open(PppoeState *s)
{
    return s->lcp_ack && s->peer_lcp_ack;
}

static bool ip_open(PppoeState *s)
{
    return lcp_open(s) && s->authenticated &&
           s->ipcp_ack && s->peer_ipcp_ack;
}

static void pppoe_reset(PppoeState *s)
{
    timer_del(s->timer);
    qemu_bh_cancel(s->arp_bh);
    s->session = 0;
    s->lcp_ack = s->peer_lcp_ack = false;
    s->peer_lcp_len = 0;
    s->authenticated = false;
    s->ipcp_started = s->ipcp_ack = s->peer_ipcp_ack = false;
    s->peer_mru = PPPOE_MTU;
    s->retries = 0;
}

static void pppoe_frame(PppoeState *s, uint16_t type, uint8_t code,
                         uint16_t session, const uint8_t *data, size_t len)
{
    uint8_t frame[1514] = { 0 };

    if (len > sizeof(frame) - 20) {
        return;
    }
    memcpy(frame, s->peer, 6);
    memcpy(frame + 6, isp_mac, 6);
    stw_be_p(frame + 12, type);
    frame[14] = 0x11;
    frame[15] = code;
    stw_be_p(frame + 16, session);
    stw_be_p(frame + 18, len);
    if (len) {
        memcpy(frame + 20, data, len);
    }
    s->to_guest(s->opaque, frame, MAX(len + 20, 60));
}

static void pppoe_ppp(PppoeState *s, uint16_t protocol,
                       const uint8_t *data, size_t len)
{
    uint8_t packet[PPPOE_MTU + 2];

    if (len > s->peer_mru || len > PPPOE_MTU) {
        return;
    }
    stw_be_p(packet, protocol);
    memcpy(packet + 2, data, len);
    pppoe_frame(s, ETH_SESS, 0, s->session, packet, len + 2);
}

static void pppoe_control(PppoeState *s, uint16_t protocol,
                           uint8_t code, uint8_t id,
                           const uint8_t *data, size_t len)
{
    uint8_t packet[PPPOE_MTU];

    if (len > sizeof(packet) - 4) {
        return;
    }
    packet[0] = code;
    packet[1] = id;
    stw_be_p(packet + 2, len + 4);
    if (len) {
        memcpy(packet + 4, data, len);
    }
    pppoe_ppp(s, protocol, packet, len + 4);
}

static void pppoe_arm(PppoeState *s)
{
    timer_mod(s->timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 3000);
}

static void pppoe_retry(void *opaque)
{
    PppoeState *s = opaque;

    if (!s->session || ip_open(s)) {
        return;
    }
    if (++s->retries > 10) {
        pppoe_frame(s, ETH_DISC, 0xa7, s->session, NULL, 0);
        pppoe_reset(s);
        return;
    }
    if (!s->lcp_ack) {
        pppoe_control(s, PPP_LCP, 1, s->lcp_id, s->lcp, sizeof(s->lcp));
    } else if (s->ipcp_started && !s->ipcp_ack) {
        pppoe_control(s, PPP_IPCP, 1, s->ipcp_id, s->ipcp,
                      sizeof(s->ipcp));
    }
    pppoe_arm(s);
}

/* Keep libslirp's Ethernet neighbour cache populated for the PPP peer. */
static void pppoe_arp(void *opaque)
{
    PppoeState *s = opaque;
    uint8_t frame[42] = { 0 };

    if (!ip_open(s)) {
        return;
    }
    memcpy(frame, isp_mac, 6);
    memcpy(frame + 6, s->peer, 6);
    stw_be_p(frame + 12, 0x0806);
    stw_be_p(frame + 14, 1);
    stw_be_p(frame + 16, 0x0800);
    frame[18] = 6;
    frame[19] = 4;
    stw_be_p(frame + 20, 2);
    memcpy(frame + 22, s->peer, 6);
    stl_be_p(frame + 28, GUEST_IP);
    memcpy(frame + 32, isp_mac, 6);
    stl_be_p(frame + 38, ISP_IP);
    s->to_slirp(s->opaque, frame, sizeof(frame));
}

static void pppoe_start_ipcp(PppoeState *s)
{
    if (!lcp_open(s) || !s->authenticated || s->ipcp_started) {
        return;
    }
    s->ipcp_started = true;
    s->ipcp_id = ++s->id;
    s->ipcp[0] = 3;
    s->ipcp[1] = 6;
    stl_be_p(s->ipcp + 2, ISP_IP);
    s->retries = 0;
    pppoe_arm(s);
    pppoe_control(s, PPP_IPCP, 1, s->ipcp_id, s->ipcp, sizeof(s->ipcp));
}

static void pppoe_configure(PppoeState *s, uint16_t protocol, uint8_t id,
                            const uint8_t *data, size_t len)
{
    uint8_t nak[PPPOE_MTU + 6], reject[PPPOE_MTU];
    size_t off, n = 0, r = 0;
    bool have_ip = false;
    bool restart = false;
    uint16_t mru = PPPOE_MTU;

    if (protocol == PPP_LCP && s->peer_lcp_ack &&
        (id != s->peer_lcp_id || len != s->peer_lcp_len ||
         memcmp(data, s->peer_lcp, len))) {
        s->lcp_ack = s->peer_lcp_ack = false;
        s->authenticated = false;
        s->ipcp_started = s->ipcp_ack = s->peer_ipcp_ack = false;
        s->lcp_id = ++s->id;
        restart = true;
    } else if (protocol == PPP_IPCP) {
        s->peer_ipcp_ack = false;
    }
    if (!ip_open(s)) {
        s->retries = 0;
        pppoe_arm(s);
    }
    for (off = 0; off < len;) {
        const uint8_t *opt = data + off;
        size_t olen;
        uint32_t desired = 0;
        bool supported = false;

        if (len - off < 2 || opt[1] < 2 || opt[1] > len - off) {
            return;
        }
        olen = opt[1];
        if (protocol == PPP_LCP) {
            if (opt[0] == 1 && olen == 4) {
                uint16_t offered = lduw_be_p(opt + 2);

                supported = true;
                if (offered != PPPOE_MTU) {
                    memcpy(nak + n, opt, olen);
                    stw_be_p(nak + n + 2, PPPOE_MTU);
                    n += olen;
                } else {
                    mru = offered;
                }
            } else if (opt[0] == 5 && olen == 6) {
                supported = true;
            }
        } else if (olen == 6) {
            if (opt[0] == 3) {
                desired = GUEST_IP;
                have_ip = true;
            } else if (opt[0] == 129 || opt[0] == 131) {
                desired = DNS_IP;
            }
            supported = desired != 0;
            if (supported && ldl_be_p(opt + 2) != desired) {
                memcpy(nak + n, opt, olen);
                stl_be_p(nak + n + 2, desired);
                n += olen;
            }
        }
        if (!supported) {
            memcpy(reject + r, opt, olen);
            r += olen;
        }
        off += olen;
    }
    if (protocol == PPP_IPCP && !have_ip) {
        nak[n++] = 3;
        nak[n++] = 6;
        stl_be_p(nak + n, GUEST_IP);
        n += 4;
    }
    if (r) {
        pppoe_control(s, protocol, 4, id, reject, r);
    } else if (n) {
        pppoe_control(s, protocol, 3, id, nak, n);
    } else {
        if (protocol == PPP_LCP) {
            s->peer_mru = mru;
            s->peer_lcp_ack = true;
            s->peer_lcp_id = id;
            s->peer_lcp_len = len;
            memcpy(s->peer_lcp, data, len);
        } else {
            s->peer_ipcp_ack = true;
        }
        pppoe_control(s, protocol, 2, id, data, len);
        if (ip_open(s)) {
            timer_del(s->timer);
            qemu_bh_schedule(s->arp_bh);
        }
    }
    if (restart) {
        pppoe_control(s, PPP_LCP, 1, s->lcp_id, s->lcp, sizeof(s->lcp));
    }
}

static void pppoe_pap(PppoeState *s, uint8_t id,
                       const uint8_t *data, size_t len)
{
    size_t ulen, plen;
    bool accepted;
    static const uint8_t ok[] = { 2, 'O', 'K' };
    static const uint8_t denied[] = { 6, 'D', 'e', 'n', 'i', 'e', 'd' };

    if (!len || !lcp_open(s)) {
        return;
    }
    ulen = data[0];
    if (len < ulen + 2) {
        return;
    }
    plen = data[ulen + 1];
    if (len != ulen + plen + 2) {
        return;
    }
    accepted = !s->username ||
        (strlen(s->username) == ulen && strlen(s->password) == plen &&
         !memcmp(s->username, data + 1, ulen) &&
         !memcmp(s->password, data + ulen + 2, plen));
    if (accepted) {
        s->authenticated = true;
        pppoe_control(s, PPP_PAP, 2, id, ok, sizeof(ok));
        pppoe_start_ipcp(s);
    } else {
        pppoe_control(s, PPP_PAP, 3, id, denied, sizeof(denied));
        pppoe_frame(s, ETH_DISC, 0xa7, s->session, NULL, 0);
        pppoe_reset(s);
    }
}

static void pppoe_cp(PppoeState *s, uint16_t protocol,
                      const uint8_t *data, size_t len)
{
    uint8_t code, id;
    size_t clen;

    if (len < 4) {
        return;
    }
    clen = lduw_be_p(data + 2);
    if (clen < 4 || clen > len) {
        return;
    }
    code = data[0];
    id = data[1];
    data += 4;
    len = clen - 4;
    if (protocol == PPP_PAP) {
        if (code == 1) {
            pppoe_pap(s, id, data, len);
        }
        return;
    }
    if (protocol == PPP_IPCP && !s->ipcp_started) {
        return;
    }
    switch (code) {
    case 1: /* Configure-Request */
        pppoe_configure(s, protocol, id, data, len);
        break;
    case 2: /* Only an exact response acknowledges our current request. */
        if (protocol == PPP_LCP && id == s->lcp_id &&
            len == sizeof(s->lcp) && !memcmp(data, s->lcp, len)) {
            s->lcp_ack = true;
        } else if (protocol == PPP_IPCP && id == s->ipcp_id &&
                   len == sizeof(s->ipcp) && !memcmp(data, s->ipcp, len)) {
            s->ipcp_ack = true;
            if (ip_open(s)) {
                timer_del(s->timer);
                qemu_bh_schedule(s->arp_bh);
            }
        }
        break;
    case 5: /* Terminate-Request */
        pppoe_control(s, protocol, 6, id, data, len);
        pppoe_frame(s, ETH_DISC, 0xa7, s->session, NULL, 0);
        pppoe_reset(s);
        break;
    case 9: /* LCP Echo-Request: replace peer magic with our magic. */
        if (protocol == PPP_LCP && lcp_open(s) && len >= 4) {
            uint8_t echo[PPPOE_MTU];

            memcpy(echo, data, len);
            memcpy(echo, s->lcp + 10, 4);
            pppoe_control(s, PPP_LCP, 10, id, echo, len);
        }
        break;
    default:
        break;
    }
}

static void pppoe_discovery(PppoeState *s, uint8_t code, uint16_t session,
                             const uint8_t *peer, const uint8_t *data,
                             size_t len)
{
    uint8_t tags[1494];
    size_t off, used = 0;
    bool service = false;

    if (code == 0xa7) {
        if (s->session && session == s->session && !memcmp(peer, s->peer, 6)) {
            pppoe_reset(s);
        }
        return;
    }
    if ((code != 0x09 && code != 0x19) || session ||
        (s->session && memcmp(peer, s->peer, 6))) {
        return;
    }
    /* Validate all tags before replying or changing session state. */
    for (off = 0; off < len;) {
        uint16_t type, tlen;

        if (len - off < 4) {
            return;
        }
        type = lduw_be_p(data + off);
        tlen = lduw_be_p(data + off + 2);
        if (tlen > len - off - 4) {
            return;
        }
        if (type == 0) {
            break;
        }
        if (type == 0x0101) {
            if (service || (tlen &&
                (tlen != strlen(s->service_name) ||
                 memcmp(data + off + 4, s->service_name, tlen)))) {
                return;
            }
            service = true;
        } else if (type == 0x0103 || type == 0x0110) {
            if (used + tlen + 4 > sizeof(tags) - 520) {
                return;
            }
            memcpy(tags + used, data + off, tlen + 4);
            used += tlen + 4;
        }
        off += tlen + 4;
    }
    if (!service) {
        return;
    }
    stw_be_p(tags + used, 0x0101);
    stw_be_p(tags + used + 2, strlen(s->service_name));
    memcpy(tags + used + 4, s->service_name, strlen(s->service_name));
    used += 4 + strlen(s->service_name);
    memcpy(s->peer, peer, 6);
    if (code == 0x09) {
        stw_be_p(tags + used, 0x0102);
        stw_be_p(tags + used + 2, strlen(s->ac_name));
        memcpy(tags + used + 4, s->ac_name, strlen(s->ac_name));
        used += 4 + strlen(s->ac_name);
        pppoe_frame(s, ETH_DISC, 0x07, 0, tags, used);
    } else if (s->session && !lcp_open(s)) {
        pppoe_frame(s, ETH_DISC, 0x65, s->session, tags, used);
    } else {
        pppoe_reset(s);
        if (++s->serial == 0 || s->serial == 0xffff) {
            s->serial = 1;
        }
        s->session = s->serial;
        s->lcp_id = ++s->id;
        s->lcp[0] = 1;
        s->lcp[1] = 4;
        stw_be_p(s->lcp + 2, PPPOE_MTU);
        s->lcp[4] = 3;
        s->lcp[5] = 4;
        stw_be_p(s->lcp + 6, PPP_PAP);
        s->lcp[8] = 5;
        s->lcp[9] = 6;
        stl_be_p(s->lcp + 10, g_random_int());
        pppoe_arm(s);
        pppoe_frame(s, ETH_DISC, 0x65, s->session, tags, used);
        pppoe_control(s, PPP_LCP, 1, s->lcp_id, s->lcp, sizeof(s->lcp));
    }
}

void pppoe_input(PppoeState *s, const uint8_t *buf, size_t len)
{
    static const uint8_t broadcast[6] = { 255, 255, 255, 255, 255, 255 };
    uint16_t type, session, plen, protocol;

    if (len < 20 || buf[14] != 0x11 || (buf[6] & 1)) {
        return;
    }
    type = lduw_be_p(buf + 12);
    session = lduw_be_p(buf + 16);
    plen = lduw_be_p(buf + 18);
    if (plen > len - 20 || plen > 1494 ||
        (memcmp(buf, isp_mac, 6) &&
         !(type == ETH_DISC && buf[15] == 0x09 &&
           !memcmp(buf, broadcast, 6)))) {
        return;
    }
    if (type == ETH_DISC) {
        pppoe_discovery(s, buf[15], session, buf + 6, buf + 20, plen);
        return;
    }
    if (type != ETH_SESS || buf[15] || !s->session ||
        session != s->session || memcmp(buf + 6, s->peer, 6) || plen < 2) {
        return;
    }
    protocol = lduw_be_p(buf + 20);
    buf += 22;
    len = plen - 2;
    if (protocol == PPP_LCP || protocol == PPP_PAP || protocol == PPP_IPCP) {
        pppoe_cp(s, protocol, buf, len);
    } else if (protocol == PPP_IP && ip_open(s) && len >= 20 &&
               (buf[0] >> 4) == 4 && ldl_be_p(buf + 12) == GUEST_IP) {
        uint8_t frame[PPPOE_MTU + 14];

        memcpy(frame, isp_mac, 6);
        memcpy(frame + 6, s->peer, 6);
        stw_be_p(frame + 12, 0x0800);
        memcpy(frame + 14, buf, len);
        s->to_slirp(s->opaque, frame, len + 14);
    } else if (lcp_open(s) && protocol != PPP_IP) {
        uint8_t reject[PPPOE_MTU - 4];
        size_t copy = MIN(len, sizeof(reject) - 2);

        stw_be_p(reject, protocol);
        memcpy(reject + 2, buf, copy);
        pppoe_control(s, PPP_LCP, 8, ++s->id, reject, copy + 2);
    }
}

void pppoe_output(PppoeState *s, const uint8_t *buf, size_t len)
{
    if (!ip_open(s) || len < 14) {
        return;
    }
    if (lduw_be_p(buf + 12) == 0x0800 && len >= 34 &&
        ldl_be_p(buf + 30) == GUEST_IP) {
        size_t iplen = lduw_be_p(buf + 16);

        if (iplen >= 20 && iplen <= len - 14) {
            pppoe_ppp(s, PPP_IP, buf + 14, iplen);
        }
    } else if (lduw_be_p(buf + 12) == 0x0806 && len >= 42 &&
               lduw_be_p(buf + 20) == 1 &&
               ldl_be_p(buf + 38) == GUEST_IP) {
        /* libslirp callbacks must not reenter slirp_input(). */
        qemu_bh_schedule(s->arp_bh);
    }
}

PppoeState *pppoe_new(const NetdevPppoeOptions *opts, PppoeSend to_guest,
                      PppoeSend to_slirp, void *opaque, Error **errp)
{
    g_autoptr(GKeyFile) file = g_key_file_new();
    g_autoptr(GError) error = NULL;
    PppoeState *s = g_new0(PppoeState, 1);
    const char *keys[] = {
        "username", "password", "ac-name", "service-name", NULL
    };
    const char *values[] = { opts->username, opts->password,
                            opts->ac_name, opts->service_name };
    char **targets[] = { &s->username, &s->password,
                        &s->ac_name, &s->service_name };
    size_t i;

    s->to_guest = to_guest;
    s->to_slirp = to_slirp;
    s->opaque = opaque;
    s->timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, pppoe_retry, s);
    s->arp_bh = qemu_bh_new(pppoe_arp, s);
    pppoe_reset(s);
    if (opts->config && !g_key_file_load_from_file(file, opts->config,
                                                 G_KEY_FILE_NONE, &error)) {
        error_setg(errp, "Cannot load PPPoE config '%s': %s",
                   opts->config, error->message);
        goto fail;
    }
    if (opts->config && !g_key_file_has_group(file, "pppoe")) {
        error_setg(errp, "PPPoE config requires a [pppoe] section");
        goto fail;
    }
    if (opts->config) {
        g_auto(GStrv) file_keys = g_key_file_get_keys(file, "pppoe",
                                                    NULL, NULL);

        for (i = 0; file_keys && file_keys[i]; i++) {
            if (!g_strv_contains(keys, file_keys[i])) {
                error_setg(errp, "Unknown PPPoE config key '%s'", file_keys[i]);
                goto fail;
            }
        }
    }
    for (i = 0; i < G_N_ELEMENTS(values); i++) {
        if (values[i]) {
            *targets[i] = g_strdup(values[i]);
        } else if (g_key_file_has_key(file, "pppoe", keys[i], NULL)) {
            *targets[i] = g_key_file_get_string(file, "pppoe", keys[i], &error);
            if (error) {
                error_setg(errp, "Invalid PPPoE config key '%s'", keys[i]);
                goto fail;
            }
        }
        if (*targets[i] && strlen(*targets[i]) > 255) {
            error_setg(errp, "PPPoE '%s' must be at most 255 bytes", keys[i]);
            goto fail;
        }
    }
    if (!!s->username != !!s->password) {
        error_setg(errp,
                   "PPPoE username and password must be specified together");
        goto fail;
    }
    if (!s->ac_name) {
        s->ac_name = g_strdup("QEMU ISP");
    }
    if (!s->service_name) {
        s->service_name = g_strdup("");
    }
    return s;

fail:
    pppoe_free(s);
    return NULL;
}

void pppoe_free(PppoeState *s)
{
    if (!s) {
        return;
    }
    timer_free(s->timer);
    qemu_bh_delete(s->arp_bh);
    g_free(s->username);
    g_free(s->password);
    g_free(s->ac_name);
    g_free(s->service_name);
    g_free(s);
}
