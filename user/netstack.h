/* A small network stack for the USB driver (user/usb.c), which owns the network adapter:
   Ethernet, ARP, IPv4, ICMP (answering pings, and pinging), UDP, a DHCP client, a DNS client,
   a TCP client (a few connections at a time), and HTTP/1.0 GET on top of it.

   It is a client stack for a small computer behind a home router: no IP options, no
   fragments, TCP data taken in order only (anything out of order is dropped and sent again
   by the other side), a window of what the receiver has room for. What it needs from
   usb.c: net_send(frame, length), net_now() in ms, net_random(), numbers nobody can guess
   (they name connections and questions, so nobody who cannot see the traffic can answer in
   the other side's place), net_poll(), which receives whatever
   arrived (calling net_input) and keeps the keyboard and mouse going while an operation
   waits, and net_give_up(), which says when a connection should stop waiting: the other
   side decides how long it sends, and must not decide how long everyone else waits. */
#pragma once
#include "lib.h"

/* A TCP connection. What it receives goes into `rx`, a ring of `max` bytes: `len` of them
   wait, from `head`. A page's buffer (`whole`) is never read before the end: what does not
   fit in it is taken and dropped, so the page is cut, not stuck. */
struct tcp {
    int state;                                   /* 0 closed, 1 syn sent, 2 open, 3 closed by peer, 4 reset */
    unsigned ip;
    unsigned short lport, rport;
    unsigned snd, rcv, una;                      /* next to send, next expected, oldest not acknowledged */
    unsigned peer_window, told;                  /* what it has room for; the end of what we said we have */
    int whole;
    unsigned char *rx;
    u64 head, len, max;
    u64 owner;                                   /* for usb.c: whose it is */
};
#define TCPS 3                                   /* 0: this service's own GET; the rest are clients' */

struct net {
    unsigned char mac[6];
    unsigned ip, mask, gw, dns, server;          /* host byte order; 0 = not yet */
    int up;                                      /* an address from DHCP */
    unsigned xid;
    int dhcp_state;                              /* 0 asking, 1 offered, 2 bound, 3 renewing */
    unsigned offer;
    int dhcp_tries;
    u64 dhcp_next;                               /* when to ask (again), or to renew */
    u64 dhcp_end, dhcp_lease;                    /* when the address stops being ours; for how long it was given */
    u64 dhcp_asked;
    int input;                                   /* 1 while a frame that arrived is handled */
    int waiting;                                 /* 1 while a packet built in `frame` waits for ARP */
    struct { unsigned ip; unsigned char mac[6]; } arp[8];
    int arp_next;
    /* ping */
    unsigned short ping_id, ping_seq;
    int ping_got;
    /* DNS */
    unsigned short dns_id, dns_port;
    unsigned dns_answer;
    int dns_done;
    /* NTP */
    unsigned short ntp_port;
    unsigned ntp_mark[2];                        /* sent as our time, and echoed: random, and checked */
    unsigned ntp_secs;                           /* Unix seconds from the last answer (0: none) */
    struct tcp tcp[TCPS];
    unsigned window;                             /* the most TCP says it has room for */
    unsigned char frame[1600];                   /* what is being built to send */
    unsigned char aframe[64];                    /* an ARP packet: never over a frame being built */
};

/* From usb.c */
static int net_send(const unsigned char *frame, unsigned len);
static u64 net_now(void);
static unsigned net_random(void);
static void net_poll(void);
static int net_give_up(void);

static unsigned short be16(const unsigned char *p) { return (unsigned short)(p[0] << 8 | p[1]); }
static unsigned be32(const unsigned char *p) { return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3]; }
static void put16(unsigned char *p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static void put32(unsigned char *p, unsigned v) { put16(p, v >> 16); put16(p + 2, v & 0xffff); }
static void mcopy(unsigned char *d, const unsigned char *s, u64 n) { for (u64 i = 0; i < n; i++) d[i] = s[i]; }
static void mzero(unsigned char *d, u64 n) { for (u64 i = 0; i < n; i++) d[i] = 0; }

static unsigned csum_add(unsigned sum, const unsigned char *p, unsigned n) {
    for (unsigned i = 0; i + 1 < n; i += 2) sum += (unsigned)(p[i] << 8 | p[i + 1]);
    if (n & 1) sum += (unsigned)(p[n - 1] << 8);
    return sum;
}
static unsigned short csum_end(unsigned sum) {
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return (unsigned short)~sum;
}

/* ---- Ethernet and ARP ---- */

static const unsigned char BCAST[6] = {255, 255, 255, 255, 255, 255};

static int eth_send(struct net *n, unsigned char *f, const unsigned char *dst, unsigned type, unsigned len) {
    mcopy(f, dst, 6);
    mcopy(f + 6, n->mac, 6);
    put16(f + 12, type);
    unsigned total = 14 + len;
    if (total < 60) { mzero(f + total, 60 - total); total = 60; }
    return net_send(f, total);
}

static void arp_learn(struct net *n, unsigned ip, const unsigned char *mac) {
    for (int i = 0; i < 8; i++) if (n->arp[i].ip == ip) { mcopy(n->arp[i].mac, mac, 6); return; }
    n->arp[n->arp_next].ip = ip;
    mcopy(n->arp[n->arp_next].mac, mac, 6);
    n->arp_next = (n->arp_next + 1) % 8;
}

static const unsigned char *arp_find(struct net *n, unsigned ip) {
    for (int i = 0; i < 8; i++) if (n->arp[i].ip == ip && ip) return n->arp[i].mac;
    return 0;
}

static void arp_packet(struct net *n, unsigned op, const unsigned char *tmac, unsigned tip, const unsigned char *dst) {
    unsigned char *a = n->aframe + 14;
    put16(a, 1); put16(a + 2, 0x0800); a[4] = 6; a[5] = 4; put16(a + 6, op);
    mcopy(a + 8, n->mac, 6); put32(a + 14, n->ip);
    mcopy(a + 18, tmac, 6); put32(a + 24, tip);
    eth_send(n, n->aframe, dst, 0x0806, 28);
}

/* The MAC for an IP address on this network: asked for, and waited for (up to a second). */
static const unsigned char *arp_resolve(struct net *n, unsigned ip) {
    const unsigned char *m = arp_find(n, ip);
    if (m) return m;
    static const unsigned char zero6[6] = {0, 0, 0, 0, 0, 0};
    if (n->input) {                                 /* an answer to what just came: ask, and let it go */
        arp_packet(n, 1, zero6, ip, BCAST);
        return 0;
    }
    n->waiting = 1;
    for (int tries = 0; tries < 3 && !m; tries++) {
        arp_packet(n, 1, zero6, ip, BCAST);
        u64 until = net_now() + 400;
        while (!(m = arp_find(n, ip)) && net_now() < until) net_poll();
    }
    n->waiting = 0;
    return m;
}

/* ---- IPv4 ---- */

static int ip_send(struct net *n, unsigned dst, unsigned proto, unsigned len) {
    unsigned hop = dst == 0xffffffffu || ((dst & n->mask) == (n->ip & n->mask) && n->ip) ? dst : n->gw;
    const unsigned char *mac = dst == 0xffffffffu ? BCAST : arp_resolve(n, hop);
    if (!mac) return 0;
    unsigned char dmac[6];
    mcopy(dmac, mac, 6);
    unsigned char *h = n->frame + 14;
    h[0] = 0x45; h[1] = 0; put16(h + 2, 20 + len); put16(h + 4, net_random() & 0xffff);
    put16(h + 6, 0x4000); h[8] = 64; h[9] = (unsigned char)proto; put16(h + 10, 0);
    put32(h + 12, n->ip); put32(h + 16, dst);
    put16(h + 10, csum_end(csum_add(0, h, 20)));
    return eth_send(n, n->frame, dmac, 0x0800, 20 + len);
}

/* The payload area of an IP packet being built. */
static unsigned char *ip_payload(struct net *n) { return n->frame + 14 + 20; }

/* ---- UDP ---- */

static int udp_send(struct net *n, unsigned dst, unsigned sport, unsigned dport, unsigned len) {
    unsigned char *u = ip_payload(n);
    put16(u, sport); put16(u + 2, dport); put16(u + 4, 8 + len); put16(u + 6, 0);   /* no checksum */
    return ip_send(n, dst, 17, 8 + len);
}

/* ---- DHCP ---- */

static unsigned dhcp_options(struct net *n, unsigned char *o, int type) {
    unsigned k = 0;
    o[k++] = 99; o[k++] = 130; o[k++] = 83; o[k++] = 99;      /* the magic cookie */
    o[k++] = 53; o[k++] = 1; o[k++] = (unsigned char)type;
    if (type == 3 && n->dhcp_state == 1) {                    /* taking an offer names it; renewing does not */
        o[k++] = 50; o[k++] = 4; put32(o + k, n->offer); k += 4;
        o[k++] = 54; o[k++] = 4; put32(o + k, n->server); k += 4;
    }
    o[k++] = 12; o[k++] = 6; mcopy(o + k, (const unsigned char *)"leanos", 6); k += 6;   /* our name */
    o[k++] = 55; o[k++] = 4; o[k++] = 1; o[k++] = 3; o[k++] = 6; o[k++] = 51;   /* mask, router, DNS, lease */
    o[k++] = 255;
    return k;
}

static void dhcp_send(struct net *n, int type) {
    unsigned char *b = ip_payload(n) + 8;
    mzero(b, 240);
    b[0] = 1; b[1] = 1; b[2] = 6; put32(b + 4, n->xid); put16(b + 10, 0x8000);
    unsigned mine = n->dhcp_state == 3 ? n->ip : 0;           /* renewing: from the address we have */
    put32(b + 12, mine);
    mcopy(b + 28, n->mac, 6);
    unsigned k = dhcp_options(n, b + 236, type);
    unsigned saved = n->ip;
    n->ip = mine;
    udp_send(n, 0xffffffffu, 68, 67, 236 + k);
    n->ip = saved;
}

/* Start over: no address, ask at once. */
static void dhcp_restart(struct net *n) {
    n->up = 0;
    n->ip = n->mask = n->gw = n->dns = 0;
    n->dhcp_state = 0;
    n->dhcp_tries = 0;
    n->dhcp_next = 0;
}

static void dhcp_input(struct net *n, const unsigned char *b, unsigned len) {
    if (len < 240 || b[0] != 2 || be32(b + 4) != n->xid || n->dhcp_state == 2) return;
    for (int i = 0; i < 6; i++) if (b[28 + i] != n->mac[i]) return;
    int type = 0;
    unsigned mask = 0, gw = 0, dns = 0, server = 0, lease = 0;
    for (unsigned i = 240; i + 1 < len && b[i] != 255;) {
        if (b[i] == 0) { i++; continue; }
        unsigned code = b[i], l = b[i + 1];
        const unsigned char *v = b + i + 2;
        if (i + 2 + l > len) break;
        if (code == 53 && l >= 1) type = v[0];
        if (code == 1 && l >= 4) mask = be32(v);
        if (code == 3 && l >= 4) gw = be32(v);
        if (code == 6 && l >= 4) dns = be32(v);
        if (code == 51 && l >= 4) lease = be32(v);
        if (code == 54 && l >= 4) server = be32(v);
        i += 2 + l;
    }
    unsigned given = be32(b + 16);
    if (type == 2 && n->dhcp_state == 0 && given) {           /* an offer: take it, on the next tick */
        n->offer = given;
        n->server = server;
        n->dhcp_state = 1;
        n->dhcp_tries = 0;
        n->dhcp_next = 0;
    } else if (type == 5 && (n->dhcp_state == 1 || n->dhcp_state == 3) && given) {   /* acknowledged */
        n->ip = given;
        n->mask = mask ? mask : 0xffffff00u;
        n->gw = gw;
        n->dns = dns ? dns : gw;
        n->dhcp_state = 2;
        n->up = 1;
        if (!lease) lease = 86400;
        if (lease < 60) lease = 60;
        n->dhcp_lease = lease == 0xffffffffu ? ~0UL / 4 : (u64)lease * 1000;
        n->dhcp_end = n->dhcp_asked + n->dhcp_lease;
        n->dhcp_next = n->dhcp_asked + n->dhcp_lease / 2;
    } else if (type == 6 && (n->dhcp_state == 1 || n->dhcp_state == 3)) dhcp_restart(n);   /* refused */
}

/* Keep an address: ask for one, take what is offered, and renew it halfway through the time it
   was given for (and again in half of what is left, at least a minute apart), all without
   waiting. An address whose time ran out is not used again. Called over and over. */
static void dhcp_tick(struct net *n) {
    u64 now = net_now();
    if (n->up && now >= n->dhcp_end) dhcp_restart(n);
    if (now < n->dhcp_next) return;
    if (n->dhcp_state == 1 && ++n->dhcp_tries > 3) dhcp_restart(n);      /* the offer went nowhere */
    if (n->dhcp_state == 2 || n->dhcp_state == 3) {
        n->dhcp_state = 3;
        n->xid = net_random();
        u64 left = (n->dhcp_end - now) / 2;
        n->dhcp_next = now + (left > 60000 ? left : 60000);
        n->dhcp_asked = now;
        dhcp_send(n, 3);
    } else if (n->dhcp_state == 1) {
        n->dhcp_next = now + 1500;
        n->dhcp_asked = now;
        dhcp_send(n, 3);
    } else {
        static const unsigned short again[5] = {1500, 1500, 3000, 6000, 15000};
        n->xid = net_random();
        n->dhcp_next = now + again[n->dhcp_tries > 4 ? 4 : n->dhcp_tries];
        n->dhcp_tries++;
        dhcp_send(n, 1);
    }
}

/* Wait up to `ms` for an address: 1 if there is one. */
static int dhcp(struct net *n, u64 ms) {
    if (!n->up && !n->dhcp_state) { n->dhcp_tries = 0; n->dhcp_next = 0; }
    for (u64 until = net_now() + ms; !n->up && net_now() < until;) {
        dhcp_tick(n);
        net_poll();
    }
    return n->up;
}

/* ---- DNS ---- */

static void dns_input(struct net *n, const unsigned char *b, unsigned len) {
    if (len < 12 || be16(b) != n->dns_id || !(b[2] & 0x80)) return;
    unsigned qd = be16(b + 4), an = be16(b + 6), i = 12;
    for (unsigned q = 0; q < qd; q++) {             /* skip the questions */
        while (i < len && b[i]) i += (b[i] & 0xc0) == 0xc0 ? 1 : (unsigned)b[i] + 1;
        i += (i < len && (b[i] & 0xc0) == 0xc0) ? 2 : 1;
        i += 4;
    }
    for (unsigned a = 0; a < an && i < len; a++) {
        if ((b[i] & 0xc0) == 0xc0) i += 2;
        else { while (i < len && b[i]) i += (unsigned)b[i] + 1; i++; }
        if (i + 10 > len) break;
        unsigned type = be16(b + i), rdl = be16(b + i + 8);
        if (type == 1 && rdl == 4 && i + 14 <= len) { n->dns_answer = be32(b + i + 10); break; }
        i += 10 + rdl;
    }
    n->dns_done = 1;
}

/* The address for `name`: a dotted quad, or asked of the DNS server. 0 if none. */
static unsigned resolve(struct net *n, const char *name) {
    unsigned parts[4] = {0, 0, 0, 0}, k = 0;
    int dotted = 1;
    for (int i = 0; name[i]; i++) {
        if (name[i] == '.') { if (++k > 3) { dotted = 0; break; } }
        else if (name[i] >= '0' && name[i] <= '9') parts[k] = parts[k] * 10 + (unsigned)(name[i] - '0');
        else { dotted = 0; break; }
    }
    if (dotted && k == 3) return parts[0] << 24 | parts[1] << 16 | parts[2] << 8 | parts[3];
    if (!n->dns) return 0;
    n->dns_id = (unsigned short)net_random();
    for (int tries = 0; tries < 3; tries++) {
        /* built again each time: what arrives while waiting may use the same buffer */
        unsigned char *q = ip_payload(n) + 8;
        put16(q, n->dns_id); put16(q + 2, 0x0100); put16(q + 4, 1); put16(q + 6, 0); put16(q + 8, 0); put16(q + 10, 0);
        unsigned i = 12;
        for (const char *p = name; *p;) {
            unsigned l = 0;
            while (p[l] && p[l] != '.') l++;
            if (!l || l > 63 || i + l + 6 > 500) return 0;
            q[i++] = (unsigned char)l;
            for (unsigned j = 0; j < l; j++) q[i++] = (unsigned char)p[j];
            p += l;
            if (*p == '.') p++;
        }
        q[i++] = 0;
        put16(q + i, 1); put16(q + i + 2, 1); i += 4;
        n->dns_done = 0;
        n->dns_answer = 0;
        n->dns_port = (unsigned short)(40000 + net_random() % 20000);
        udp_send(n, n->dns, n->dns_port, 53, i);
        u64 until = net_now() + 1500;
        while (!n->dns_done && net_now() < until) net_poll();
        if (n->dns_done) return n->dns_answer;
    }
    return 0;
}

/* ---- ICMP ---- */

static void icmp_input(struct net *n, unsigned src, const unsigned char *p, unsigned len) {
    if (len < 8) return;
    if (p[0] == 8) {                                /* someone pings us: answer */
        unsigned char *r = ip_payload(n);
        if (len > 1400) return;
        mcopy(r, p, len);
        r[0] = 0;
        put16(r + 2, 0);
        put16(r + 2, csum_end(csum_add(0, r, len)));
        ip_send(n, src, 1, len);
    } else if (p[0] == 0 && be16(p + 4) == n->ping_id && be16(p + 6) == n->ping_seq) {
        n->ping_got = 1;
    }
}

/* Ping `ip` once: the round trip in ms, or -1 if no answer within a second and a half. */
static long ping(struct net *n, unsigned ip) {
    unsigned char *p = ip_payload(n);
    n->ping_id = (unsigned short)net_random();
    n->ping_seq++;
    p[0] = 8; p[1] = 0; put16(p + 2, 0); put16(p + 4, n->ping_id); put16(p + 6, n->ping_seq);
    for (int i = 0; i < 32; i++) p[8 + i] = (unsigned char)('a' + i % 26);
    put16(p + 2, csum_end(csum_add(0, p, 40)));
    n->ping_got = 0;
    u64 t0 = net_now();
    if (!ip_send(n, ip, 1, 40)) return -1;
    u64 until = t0 + 1500;
    while (!n->ping_got && net_now() < until) net_poll();
    return n->ping_got ? (long)(net_now() - t0) : -1;
}

/* ---- TCP ---- */

enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };
#define MSS 1460

static int tcp_send(struct net *n, struct tcp *c, unsigned flags, const unsigned char *data, unsigned len) {
    unsigned char *t = ip_payload(n);
    u64 room = c->whole ? c->max : c->max - c->len;
    unsigned window = room > n->window ? n->window : (unsigned)room, hl = flags & SYN ? 24 : 20;
    put16(t, c->lport); put16(t + 2, c->rport);
    put32(t + 4, c->snd); put32(t + 8, c->rcv);
    t[12] = (unsigned char)(hl << 2); t[13] = (unsigned char)flags; put16(t + 14, window); put16(t + 16, 0); put16(t + 18, 0);
    if (flags & SYN) { t[20] = 2; t[21] = 4; put16(t + 22, MSS); }     /* the largest segment we take */
    c->told = c->rcv + window;
    if (len) mcopy(t + hl, data, len);
    unsigned char pseudo[12];
    put32(pseudo, n->ip); put32(pseudo + 4, c->ip); pseudo[8] = 0; pseudo[9] = 6; put16(pseudo + 10, hl + len);
    put16(t + 16, csum_end(csum_add(csum_add(0, pseudo, 12), t, hl + len)));
    return ip_send(n, c->ip, 6, hl + len);
}

static void tcp_input(struct net *n, unsigned src, const unsigned char *t, unsigned len) {
    if (len < 20) return;
    unsigned char pseudo[12];
    put32(pseudo, src); put32(pseudo + 4, n->ip); pseudo[8] = 0; pseudo[9] = 6; put16(pseudo + 10, len);
    if (csum_end(csum_add(csum_add(0, pseudo, 12), t, len))) return;
    struct tcp *c = 0;
    for (int i = 0; i < TCPS; i++)
        if (n->tcp[i].state && n->tcp[i].state != 4 && src == n->tcp[i].ip && be16(t) == n->tcp[i].rport &&
            be16(t + 2) == n->tcp[i].lport) c = &n->tcp[i];
    if (!c) return;
    unsigned seq = be32(t + 4), ack = be32(t + 8), off = (unsigned)(t[12] >> 4) * 4, flags = t[13];
    if (off < 20 || off > len) return;
    if (c->state == 1) {
        if (!(flags & ACK) || ack != c->snd + 1) return;
        if (flags & RST) { c->state = 4; return; }
        if (!(flags & SYN)) return;
        c->snd++;
        c->una = c->snd;
        c->rcv = seq + 1;
        c->peer_window = be16(t + 14);
        c->state = 2;
        tcp_send(n, c, ACK, 0, 0);
        return;
    }
    if (flags & RST) {                              /* only one that knows where we are (RFC 5961) */
        if (seq == c->rcv) c->state = 4;
        return;
    }
    if (!(flags & ACK)) return;
    unsigned dlen = len - off, skip = c->rcv - seq;
    const unsigned char *data = t + off;
    if (skip && skip <= dlen) { data += skip; dlen -= skip; seq += skip; }   /* some of it came before */
    if (seq == c->rcv && dlen && c->state == 2) {   /* in order: take it (as much as fits) */
        u64 room = c->max - c->len;
        unsigned take = dlen < room ? dlen : (unsigned)room;
        for (unsigned i = 0; i < take; i++) c->rx[(c->head + c->len + i) % c->max] = data[i];
        c->len += take;
        c->rcv += c->whole ? dlen : take;
    }
    if ((flags & FIN) && seq + dlen == c->rcv && c->state == 2) {
        c->rcv++;
        c->state = 3;
    }
    if ((int)(ack - c->una) > 0 && (int)(ack - c->snd) <= 0) c->una = ack;
    c->peer_window = be16(t + 14);
    if (len - off || (flags & FIN)) tcp_send(n, c, ACK, 0, 0);
}

/* Connect to ip:port, with `rx` (`max` bytes) for what comes: 1 once open. Every wait below
   ends when net_give_up() says so. */
static int tcp_open(struct net *n, struct tcp *c, unsigned ip, unsigned port, unsigned char *rx, u64 max, int whole) {
    c->ip = ip;
    c->rport = (unsigned short)port;
    c->lport = (unsigned short)(49152 + net_random() % 16000);
    c->snd = net_random();
    c->rcv = 0;
    c->rx = rx;
    c->head = c->len = 0;
    c->max = max;
    c->whole = whole;
    c->state = 1;
    for (int tries = 0; tries < 4 && c->state == 1 && !net_give_up(); tries++) {
        tcp_send(n, c, SYN, 0, 0);
        u64 until = net_now() + (1000UL << tries);
        while (c->state == 1 && net_now() < until && !net_give_up()) net_poll();
    }
    if (c->state != 2) { c->state = 0; return 0; }
    return 1;
}

/* Send `len` bytes, a segment at a time, each sent again until it is acknowledged: 1 if all
   were. */
static int tcp_write(struct net *n, struct tcp *c, const unsigned char *data, unsigned len) {
    while (len) {
        unsigned k = len < 1400 ? len : 1400, start = c->snd;
        if (c->peer_window && k > c->peer_window) k = c->peer_window;
        for (int tries = 0; c->una != start + k; tries++) {
            if (tries == 6 || c->state < 2 || c->state == 4 || net_give_up()) return 0;
            c->snd = start;
            tcp_send(n, c, PSH | ACK, data, k);
            c->snd = start + k;
            u64 until = net_now() + (500UL << tries);
            while (c->state >= 2 && c->state != 4 && c->una != start + k && net_now() < until && !net_give_up()) net_poll();
        }
        data += k;
        len -= k;
    }
    return 1;
}

/* Take up to `max` bytes of what has come. The other side is told of the room this makes once
   it could send at least two segments more than it knew. */
static u64 tcp_read(struct net *n, struct tcp *c, unsigned char *out, u64 max) {
    u64 k = c->len < max ? c->len : max;
    for (u64 i = 0; i < k; i++) out[i] = c->rx[(c->head + i) % c->max];
    c->head = (c->head + k) % c->max;
    c->len -= k;
    u64 room = c->max - c->len;
    if (room > n->window) room = n->window;
    if (c->state == 2 && (int)(c->rcv + (unsigned)room - c->told) >= 2 * MSS) tcp_send(n, c, ACK, 0, 0);
    return k;
}

/* Done with it: say so (or, if the other side is still sending, reset it), and forget it. */
static void tcp_close(struct net *n, struct tcp *c) {
    if (c->state == 3) tcp_send(n, c, FIN | ACK, 0, 0);
    else if (c->state == 1 || c->state == 2) tcp_send(n, c, RST | ACK, 0, 0);
    c->state = 0;
}

/* Connect to ip:port, send `req`, and take everything the other side sends until it
   closes, into `out` (up to `max`). The bytes received, or -1. Every wait ends when
   net_give_up() says so: the connection is reset, and nothing of it is kept. */
static long tcp_exchange(struct net *n, unsigned ip, unsigned port, const unsigned char *req, unsigned rlen,
                         unsigned char *out, u64 max) {
    struct tcp *c = &n->tcp[0];
    if (!tcp_open(n, c, ip, port, out, max, 1)) return -1;
    if (!tcp_write(n, c, req, rlen) && !c->len) { tcp_close(n, c); return -1; }
    /* The answer: until the other side closes, or sends nothing for 10 seconds. A byte now
       and then would keep that wait going for as long as the other side liked. */
    u64 idle = net_now(), seen = c->len;
    while (c->state == 2 && net_now() - idle < 10000 && !net_give_up()) {
        net_poll();
        if (c->len != seen) { seen = c->len; idle = net_now(); }
    }
    int ok = c->state == 3 || (c->state == 2 && !net_give_up());
    tcp_close(n, c);
    return ok ? (long)c->len : -1;
}

/* ---- what arrives ---- */

static void net_take(struct net *n, const unsigned char *f, unsigned len) {
    if (len < 14) return;
    unsigned type = be16(f + 12);
    if (type == 0x0806 && len >= 42) {              /* ARP */
        const unsigned char *a = f + 14;
        unsigned op = be16(a + 6), sip = be32(a + 14), tip = be32(a + 24);
        if (sip) arp_learn(n, sip, a + 8);
        if (op == 1 && tip == n->ip && n->ip) arp_packet(n, 2, a + 8, sip, a + 8);
        return;
    }
    if (n->waiting) return;                         /* `frame` is taken: whoever sent this sends it again */
    if (type != 0x0800 || len < 34) return;
    const unsigned char *h = f + 14;
    unsigned ihl = (unsigned)(h[0] & 15) * 4, total = be16(h + 2), proto = h[9], src = be32(h + 12);
    if ((h[0] >> 4) != 4 || ihl < 20 || total < ihl || 14 + total > len || (be16(h + 6) & 0x3fff)) return;
    if (csum_end(csum_add(0, h, ihl))) return;
    unsigned dst = be32(h + 16);
    if (n->ip && dst != n->ip && dst != 0xffffffffu && dst != (n->ip | ~n->mask)) return;   /* not for us */
    const unsigned char *p = h + ihl;
    unsigned plen = total - ihl;
    if (proto == 1) icmp_input(n, src, p, plen);
    else if (proto == 6) tcp_input(n, src, p, plen);
    else if (proto == 17 && plen >= 8) {
        unsigned dport = be16(p + 2), ulen = be16(p + 4);
        if (ulen < 8 || ulen > plen) return;
        if (dport == 68) dhcp_input(n, p + 8, ulen - 8);
        else if (be16(p) == 53 && src == n->dns && dport == n->dns_port) dns_input(n, p + 8, ulen - 8);
        else if (dport == n->ntp_port && ulen - 8 >= 48) {
            const unsigned char *m = p + 8;
            unsigned secs = be32(m + 40);                   /* the server's transmit time */
            if ((m[0] & 7) == 4 && m[1] && be32(m + 24) == n->ntp_mark[0] && be32(m + 28) == n->ntp_mark[1] && secs > 2208988800u) n->ntp_secs = secs - 2208988800u;   /* since 1900 */
        }
    }
}

/* A frame that arrived. What it makes us send never waits (arp_resolve). */
static void net_input(struct net *n, const unsigned char *f, unsigned len) {
    int was = n->input;
    n->input = 1;
    net_take(n, f, len);
    n->input = was;
}

/* ---- NTP ---- */

/* Ask the time server at `ip` (UDP `port`, 123 normally) what time it is: Unix seconds, or 0
   if it did not answer. SNTP, one question: accurate to about the round trip. */
static unsigned ntp_time(struct net *n, unsigned ip, unsigned port) {
    for (int tries = 0; tries < 3; tries++) {
        unsigned char *q = ip_payload(n) + 8;
        mzero(q, 48);
        q[0] = 0x23;                                        /* version 4, client */
        for (int k = 0; k < 2; k++) { n->ntp_mark[k] = net_random(); put32(q + 40 + 4 * k, n->ntp_mark[k]); }
        n->ntp_port = (unsigned short)(40000 + net_random() % 20000);
        n->ntp_secs = 0;
        udp_send(n, ip, n->ntp_port, port, 48);
        u64 until = net_now() + 1500;
        while (!n->ntp_secs && net_now() < until) net_poll();
        if (n->ntp_secs) return n->ntp_secs;
    }
    return 0;
}

/* ---- HTTP ---- */

/* The value of the header `name` (in small letters, with the line end before it and its colon)
   in the `n` bytes at `h`, into `out`: empty if it is not there or does not fit. */
static void find_header(const unsigned char *h, u64 n, const char *name, char *out, u64 max) {
    out[0] = 0;
    u64 l = 0;
    while (name[l]) l++;
    for (u64 i = 0; i + l < n; i++) {
        u64 k = 0;
        while (k < l && (h[i + k] >= 'A' && h[i + k] <= 'Z' ? h[i + k] + 32 : h[i + k]) == (unsigned char)name[k]) k++;
        if (k < l) continue;
        i += l;
        while (i < n && h[i] == ' ') i++;
        for (k = 0; i + k < n && h[i + k] > ' ' && h[i + k] < 127; k++) {
            if (k + 1 >= max) { out[0] = 0; return; }
            out[k] = (char)h[i + k];
        }
        out[k] = 0;
        return;
    }
}

/* GET http://host[:port]/path into `out`: the body's length, or -1; *http_status gets the HTTP
   status, *body the offset of the body in `out`. */
static long http_get(struct net *n, const char *url, unsigned char *out, u64 max, int *http_status, u64 *body) {
    const char *p = url;
    if (p[0] == 'h' && p[1] == 't' && p[2] == 't' && p[3] == 'p' && p[4] == ':' && p[5] == '/' && p[6] == '/') p += 7;
    else if (p[0] == 'h' && p[1] == 't' && p[2] == 't' && p[3] == 'p' && p[4] == 's' && p[5] == ':') return -2;
    char host[128];
    int h = 0;
    unsigned port = 80;
    while (*p && *p != '/' && *p != ':' && h < 127) host[h++] = *p++;
    host[h] = 0;
    if (*p == ':') { p++; port = 0; while (*p >= '0' && *p <= '9') port = port * 10 + (unsigned)(*p++ - '0'); }
    const char *path = *p ? p : "/";
    unsigned ip = resolve(n, host);
    if (!ip) return -3;
    unsigned char req[400];
    unsigned k = 0;
    const char *parts[] = {"GET ", path, " HTTP/1.0\r\nHost: ", host, "\r\nUser-Agent: leanos\r\nConnection: close\r\n\r\n"};
    for (int i = 0; i < 5; i++) for (const char *s = parts[i]; *s && k < sizeof req; s++) req[k++] = (unsigned char)*s;
    long got = tcp_exchange(n, ip, port, req, k, out, max);
    if (got < 12) return -1;
    *http_status = 0;
    for (int i = 9; i < 12; i++) *http_status = *http_status * 10 + (out[i] - '0');
    for (u64 i = 0; i + 3 < (u64)got; i++)
        if (out[i] == '\r' && out[i + 1] == '\n' && out[i + 2] == '\r' && out[i + 3] == '\n') {
            *body = i + 4;
            return got - (long)(i + 4);
        }
    return -1;
}
