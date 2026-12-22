/*
 * The Ethernet simulator: the Pi 4 port's driver (user/genet.c), the network stack
 * (user/netstack.h) and the machine layer's side of the controller (arch/genet.c), compiled
 * for the host and run against a model of a GENET v5, its PHY, and a small network behind it,
 * with the Lean kernel itself (Oracle.lean runs `sysEth`) deciding every system call. QEMU has
 * no GENET, so this is how the port is tested before it meets a Pi.
 *
 * What is modelled, from U-Boot's and Linux's drivers (there is no public datasheet):
 *   - memory twice, as in test/xhci-sim/: what the controller sees and what the processor
 *     sees, which meet only through cache maintenance. A receive buffer the processor dirtied
 *     and never dropped would be written back over a frame, so that is a violation;
 *   - the descriptors, ring 16's registers and indexes (modulo 65536, and, as on some chips,
 *     refusing to be set to 0), the DMA engines' enable and status, the MAC's command
 *     register, its address filter, the PHY's registers behind MDIO, with its reset, its latched
 *     link bit, a speed agreed after a delay, and the two delay settings a Pi 4 needs: with
 *     either wrong, frames are lost;
 *   - DMA only to where the kernel says the packet buffers are: anything else is a violation,
 *     and so is a descriptor or ring register written while its engine runs;
 *   - a network: a router that answers ARP, DHCP (with a lease of two minutes), pings and DNS,
 *     and a TCP server that sends a file, drops some segments and sends some twice.
 * Not modelled: timing beyond milliseconds, pause frames, checksums in hardware, the wire.
 *
 * Usage: sim ORACLE-COMMAND...   (exit status 0 if every check held)
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../arch/genet.h"

static int violations, failures;
static void violation(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("VIOLATION: ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    if (++violations > 20) exit(1);
}
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static uint64_t now_us;

/* ---- memory ---- */

#define NBUF 24
#define BUFB 2048
static uint64_t buf_pa[NBUF];                     /* `ethBuf`, from the kernel */
static unsigned char ram[NBUF * BUFB];            /* what the controller sees */
static unsigned char dma_area[164 * 4096];        /* the driver's DMA area, as the processor sees it */
#define CPU (dma_area + 148 * 4096)
static unsigned char seen[NBUF * BUFB];           /* CPU as of the last maintenance of each line */

static long place(uint64_t pa, uint64_t len, const char *who) {
    if (pa < buf_pa[0] || pa + len > buf_pa[0] + sizeof ram) {
        violation("%s at %#llx (%llu bytes), outside the packet buffers", who, (unsigned long long)pa, (unsigned long long)len);
        return -1;
    }
    return (long)(pa - buf_pa[0]);
}
void genet_clean(uint64_t pa, uint64_t len) {
    long o = place(pa, len, "a cache clean");
    if (o < 0) return;
    len = (len + 63) & ~63UL;
    memcpy(ram + o, CPU + o, len);
    memcpy(seen + o, CPU + o, len);
}
void genet_invalidate(uint64_t pa, uint64_t len) {
    long o = place(pa, len, "a cache invalidate");
    if (o < 0) return;
    memcpy(CPU + o, ram + o, len);
    memcpy(seen + o, ram + o, len);
}
uint64_t genet_buf(uint64_t k) { return buf_pa[k % NBUF]; }
static const uint8_t MAC[6] = {0xdc, 0xa6, 0x32, 0x01, 0x02, 0x03};
static int have_mac = 1;
int genet_mac(uint8_t mac[6]) { if (have_mac) memcpy(mac, MAC, 6); return have_mac; }
void genet_udelay(uint64_t us) { now_us += us; }

static char console[1 << 16];
static void con(const char *s) { if (strlen(console) + strlen(s) + 1 < sizeof console) strcat(console, s); }
void kputs(const char *s) { con(s); }
void kputhex(uint64_t v) { char b[32]; snprintf(b, sizeof b, "%#llx", (unsigned long long)v); con(b); }
void kputdec(uint64_t v) { char b[32]; snprintf(b, sizeof b, "%llu", (unsigned long long)v); con(b); }
void kpanic(const char *m) { printf("FAIL: kernel panic: %s\n", m); exit(1); }

/* ---- the controller ---- */

static uint32_t reg[0x10000 / 4];
#define G(o) reg[(o) / 4]
static int sticky;                                /* the chip keeps its indexes */
static uint32_t start_at;                         /* and starts them here */
static struct {
    int up, reset_until, an_until;                /* a cable; ms */
    int latched_down;
    uint16_t r[32], aux7, clk;
    int gig, lpa;
} P;
static int rx_dropped, rx_done, tx_done;
static void wire_out(const unsigned char *f, unsigned len);

static void phy_reset(void) {
    memset(P.r, 0, sizeof P.r);
    P.r[0] = 0x1140; P.r[2] = 0x600d; P.r[3] = 0x84a2; P.r[4] = 0x01e1; P.r[9] = 0x0200;
    P.aux7 = 0x2007; P.clk = 0x0200;              /* as it wakes: neither delay as a Pi needs */
}
static int ms(void) { return (int)(now_us / 1000); }
static int linked(void) { return P.up && ms() >= P.reset_until && ms() >= P.an_until; }
static uint16_t phy_read(int r) {
    if (r == 0) return (uint16_t)(P.r[0] | (ms() < P.reset_until ? 0x8000 : 0));
    if (r == 1) {
        uint16_t v = (uint16_t)(0x7949 | (linked() ? 0x20 : 0) | (linked() && !P.latched_down ? 4 : 0));
        P.latched_down = !linked();
        return v;
    }
    if (r == 5) return (uint16_t)(linked() ? P.lpa : 0);
    if (r == 10) return (uint16_t)(linked() && P.gig && (P.r[9] & 0x200) ? 0x3800 : 0);
    if (r == 0x18) return (P.r[0x18] & 7) == 7 && P.r[0x18] >> 12 == 7 ? P.aux7 : 0;
    if (r == 0x1c) return (uint16_t)((P.r[0x1c] & 0x7c00) | ((P.r[0x1c] >> 10 & 31) == 3 ? P.clk : 0));
    return P.r[r];
}
static void phy_write(int r, uint16_t v) {
    if (r == 0 && v & 0x8000) { phy_reset(); P.reset_until = ms() + 15; return; }
    if (ms() < P.reset_until) violation("PHY register %d written while it resets", r);
    if (r == 0 && v & 0x0200) { P.an_until = ms() + 1800; v &= (uint16_t)~0x0200; }
    if (r == 0x18 && v & 0x8000 && (v & 7) == 7) P.aux7 = v & 0x7fff;
    if (r == 0x1c && v & 0x8000 && (v >> 10 & 31) == 3) P.clk = v & 0x3ff;
    P.r[r] = v;
}
static int speed(void) { return P.gig ? 2 : P.lpa & 0x180 ? 1 : 0; }
/* Do frames get through? The link, the MAC told its speed, RGMII on, and the clock delays. */
static int wire_ok(void) {
    uint32_t oob = G(0x8c), cmd = G(0x808);
    return linked() && (int)(cmd >> 2 & 3) == speed() && (oob & 0x50) == 0x50 && !(oob & 0x10020) &&
           (P.aux7 & 0x100) && !(P.clk & 0x200) && G(0x04) == 3 && !(cmd & (1u << 13 | 1u << 15));
}

static int engine(uint32_t base) { return (G(base + 4) & 1) && (G(base + 4) & 1u << 17) && (G(base) & 1u << 16); }

uint32_t genet_r32(uint32_t off) {
    if (off >= 0x10000 || off % 4) { violation("register %#x read", off); return 0; }
    if (off == 0x3048 || off == 0x5048) return !(G(off - 4) & 1);
    return G(off);
}

static void transmit(void) {
    while ((G(0x5008) & 0xffff) != (G(0x500c) & 0xffff)) {
        if (!engine(0x5040)) return;
        uint32_t n = G(0x5010) >> 16, i = (G(0x5008) & 0xffff) % n, st = G(0x4000 + 12 * i);
        if (G(0x502c) != i * 3 && G(0x5008) == start_at) violation("the transmit pointer does not match its index");
        uint32_t len = st >> 16;
        uint64_t pa = G(0x4004 + 12 * i) | (uint64_t)G(0x4008 + 12 * i) << 32;
        if ((st & 0x6000) != 0x6000) violation("a transmit descriptor that is not one whole frame");
        if (len < 14 || len > 1518) violation("a frame of %u bytes sent", len);
        long o = place(pa, len, "a transmit");
        G(0x5008) = (G(0x5008) + 1) & 0xffff;
        tx_done++;
        if (o >= 0 && (G(0x808) & 1) && wire_ok()) wire_out(ram + o, len);
    }
}

void genet_w32(uint32_t off, uint32_t v) {
    if (off >= 0x10000 || off % 4) { violation("register %#x written", off); return; }
    int rdesc = off >= 0x2000 && off < 0x2c00, tdesc = off >= 0x4000 && off < 0x4c00;
    if ((rdesc || (off >= 0x3000 && off < 0x3040 && off != 0x300c)) && G(0x3044) & 1)
        violation("receive register %#x written while the engine runs", off);
    if (off >= 0x5000 && off < 0x5040 && off != 0x500c && G(0x5044) & 1)
        violation("transmit register %#x written while the engine runs", off);
    if ((rdesc || tdesc) && off % 12 == (rdesc ? 0x2004 : 0x4004) % 12) place(v, BUFB, "a descriptor's address");
    if ((rdesc || tdesc) && off % 12 == (rdesc ? 0x2008 : 0x4008) % 12 && v) violation("a descriptor past 4 GiB");
    if (sticky && (off == 0x3008 || off == 0x5008)) return;
    if (off == 0xe14) {
        int r = v >> 16 & 31;
        if (v & 1u << 29) {
            now_us += 25;
            if ((v >> 21 & 31) != 1) v |= 1u << 28;
            else if ((v >> 26 & 3) == 2) v = (v & 0xffff0000u) | phy_read(r);
            else phy_write(r, (uint16_t)v);
            v &= ~(1u << 29);
        }
        G(off) = v;
        return;
    }
    G(off) = v;
    if (off == 0x500c) transmit();
}

/* A frame from the wire: into the next free receive buffer, two bytes in. */
static void wire_in(const unsigned char *f, unsigned len) {
    unsigned char padded[60] = {0};
    if (len < 60) { memcpy(padded, f, len); f = padded; len = 60; }
    static const unsigned char all[6] = {255, 255, 255, 255, 255, 255};
    unsigned char mine[6] = {(unsigned char)(G(0x80c) >> 24), (unsigned char)(G(0x80c) >> 16), (unsigned char)(G(0x80c) >> 8),
                             (unsigned char)G(0x80c), (unsigned char)(G(0x810) >> 8), (unsigned char)G(0x810)};
    if (memcmp(f, all, 6) && memcmp(f, mine, 6)) return;
    if (!engine(0x3040) || !(G(0x808) & 2) || !wire_ok()) return;
    uint32_t n = G(0x3010) >> 16, prod = G(0x3008) & 0xffff, cons = G(0x300c) & 0xffff;
    if (!n || G(0x301c) != n * 3 - 1) { violation("the receive ring's end does not match its size"); return; }
    if (((prod - cons) & 0xffff) >= n) { rx_dropped++; return; }
    uint32_t i = prod % n;
    uint64_t pa = G(0x2004 + 12 * i) | (uint64_t)G(0x2008 + 12 * i) << 32;
    long o = place(pa, len + 2, "a receive");
    if (o < 0) return;
    if (o / BUFB >= 16) violation("a frame received into a transmit buffer");
    if (memcmp(CPU + o, seen + o, BUFB)) violation("receive buffer %ld is dirty in the cache", o / BUFB);
    ram[o] = ram[o + 1] = 0;
    memcpy(ram + o + 2, f, len);
    G(0x2000 + 12 * i) = (len + 2) << 16 | 0x6000;
    G(0x3008) = (prod + 1) & 0xffff;
    rx_done++;
}

/* ---- the kernel, on a pipe ---- */

static FILE *to_oracle, *from_oracle;
static void oracle_start(char **argv) {
    int in[2], out[2];
    if (pipe(in) || pipe(out)) { perror("pipe"); exit(2); }
    if (fork() == 0) {
        dup2(in[0], 0);
        dup2(out[1], 1);
        close(in[1]);
        close(out[0]);
        execvp(argv[0], argv);
        perror("exec oracle");
        _exit(2);
    }
    close(in[0]);
    close(out[1]);
    to_oracle = fdopen(in[1], "w");
    from_oracle = fdopen(out[0], "r");
    fprintf(to_oracle, "bufs\n");
    fflush(to_oracle);
    for (int k = 0; k < NBUF; k++) {
        char line[100];
        if (!fgets(line, sizeof line, from_oracle)) { printf("FAIL: the oracle did not start\n"); exit(1); }
        buf_pa[k] = strtoull(line, 0, 10);
        if (buf_pa[k] != buf_pa[0] + (uint64_t)k * BUFB) { printf("FAIL: ethBuf %d is out of place\n", k); exit(1); }
    }
    if (buf_pa[0] != 0x04000000UL + (1024UL * 17 + 28 + 148) * 4096) { printf("FAIL: the driver looks for its buffers elsewhere\n"); exit(1); }
}

/* ---- the driver, and what it needs from lib.h and usb.c ---- */

typedef unsigned long u64;
struct res { union { u64 x[7]; u64 status; }; };
enum { SYS_YIELD = 1, SYS_ETH = 29 };
enum { OK = 0, BAD_ARG = 2, IO = 5 };
#define USB 6
static int refused;
static struct res sys(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4) {
    struct res r = {.x = {OK}};
    (void)a4;
    if (n != SYS_ETH) return r;
    /* Reading a register is the same question every time: ask the kernel once for each. */
    static unsigned char may_read[0x10000 / 4];
    unsigned long long st, op, a, b;
    if (a1 == 0 && a2 < 0x10000 && a2 % 4 == 0 && may_read[a2 / 4]) { st = 0; op = 1; a = a2; b = 0; }
    else {
        char line[200];
        fprintf(to_oracle, "e %lu %lu %lu %lu\n", a0, a1, a2, a3);
        fflush(to_oracle);
        if (!fgets(line, sizeof line, from_oracle) || sscanf(line, "%llu %llu %llu %llu", &st, &op, &a, &b) != 4) {
            printf("FAIL: the oracle said something else\n");
            exit(1);
        }
        if (a1 == 0 && op == 1) may_read[a2 / 4] = 1;
    }
    r.x[0] = st;
    if (st) refused++;
    if (op) {
        uint32_t v = 0;
        if (!genet_request(op, a, b, &v)) r.x[0] = IO;
        else if (op == 1) r.x[1] = v;
    }
    now_us += 1;
    return r;
}
#define sys0(n) sys(n, 0, 0, 0, 0, 0)
struct line { char b[200]; u64 n; };
static void put_s(struct line *l, const char *s) { while (*s && l->n < sizeof l->b - 1) l->b[l->n++] = *s++; }
static void put_hex2(struct line *l, unsigned v) { char b[3]; snprintf(b, 3, "%02x", v & 255); put_s(l, b); }
static u64 millis(void) { return now_us / 1000; }
static void world(void);
static void sleep_ms(u64 m) { now_us += m * 1000; world(); }
#include "../../user/netstack.h"
struct usb { struct line l; unsigned char *dma; int eth, eth_link; unsigned eth_cons; u64 eth_looked; struct net net; };
static struct usb U0;
static char said[4096];
static void say(struct usb *u) { u->l.b[u->l.n] = 0; printf("  | %s\n", u->l.b); snprintf(said, sizeof said, "%s", u->l.b); u->l.n = 0; }
#include "../../user/genet.c"

static int net_send(const unsigned char *f, unsigned len) { return eth_out(&U0, f, len); }
static u64 net_now(void) { return millis(); }
static unsigned net_random(void) { static unsigned x = 88172645; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
static int net_give_up(void) { return 0; }
static void net_poll(void) { world(); if (!eth_poll(&U0)) now_us += 1000; }

/* ---- the network behind the cable ---- */

#define ME 0xC0A80132u                            /* 192.168.1.50, what DHCP gives */
#define ROUTER 0xC0A80101u
#define SERVER 0x5DB8D822u
#define FILE_LEN 300000u
static const unsigned char RMAC[6] = {2, 0, 0, 0, 0, 1};
static int dhcp_discovers, dhcp_requests, dhcp_renewals, dhcp_deaf, arp_deaf;
static unsigned char late[64][1600];
static unsigned late_len[64];
static int nlate;

static void reply(const unsigned char *f, unsigned len) {   /* on the wire, for the next `world` */
    if (nlate == 64) { rx_dropped++; return; }
    memcpy(late[nlate], f, len);
    late_len[nlate++] = len;
}
static void ip_reply(unsigned src, unsigned dst, int proto, const unsigned char *p, unsigned len) {
    unsigned char f[1600] = {0};
    memcpy(f, U0.net.mac, 6); memcpy(f + 6, RMAC, 6); put16(f + 12, 0x0800);
    unsigned char *h = f + 14;
    h[0] = 0x45; put16(h + 2, 20 + len); put16(h + 6, 0x4000); h[8] = 60; h[9] = (unsigned char)proto;
    put32(h + 12, src); put32(h + 16, dst); put16(h + 10, csum_end(csum_add(0, h, 20)));
    memcpy(h + 20, p, len);
    reply(f, 34 + len);
}
static struct { int on; unsigned port, seq, acked, fin, window, sent_until; u64 again; unsigned rcv; int got; } S;
static unsigned char file_byte(unsigned i) { return (unsigned char)(i * 7 + (i >> 9)); }
static void tcp_reply(unsigned seq, unsigned flags, unsigned from, unsigned len) {
    unsigned char t[1500] = {0}, ps[12] = {0};
    put16(t, 80); put16(t + 2, S.port); put32(t + 4, seq); put32(t + 8, S.rcv); t[12] = 0x50; t[13] = (unsigned char)flags;
    put16(t + 14, 60000);
    for (unsigned i = 0; i < len; i++) t[20 + i] = file_byte(from + i);
    put32(ps, SERVER); put32(ps + 4, ME); ps[9] = 6; put16(ps + 10, 20 + len);
    put16(t + 16, csum_end(csum_add(csum_add(0, ps, 12), t, 20 + len)));
    ip_reply(SERVER, ME, 6, t, 20 + len);
}
/* Send what the window lets it, dropping one segment in 40 and sending one in 50 twice. */
static void tcp_push(void) {
    static unsigned nth;
    while (S.on == 2 && S.sent_until < FILE_LEN && S.sent_until - S.acked + 1460 <= S.window && nlate < 12) {
        unsigned k = FILE_LEN - S.sent_until < 1460 ? FILE_LEN - S.sent_until : 1460;
        nth++;
        if (nth % 40) tcp_reply(S.seq + S.sent_until, 0x18, S.sent_until, k);
        if (nth % 50 == 0) tcp_reply(S.seq + S.sent_until, 0x18, S.sent_until, k);
        S.sent_until += k;
        S.again = now_us + 40000;
    }
    if (S.on == 2 && S.acked < FILE_LEN && now_us > S.again) { S.sent_until = S.acked; S.again = now_us + 40000; }
    if (S.on == 2 && S.acked == FILE_LEN && !S.fin) { S.fin = 1; tcp_reply(S.seq + FILE_LEN, 0x11, 0, 0); }
}

static void wire_out(const unsigned char *f, unsigned len) {
    if (memcmp(f + 6, MAC, 6)) violation("a frame sent from another address");
    unsigned type = be16(f + 12);
    if (type == 0x0806) {
        const unsigned char *a = f + 14;
        if (be16(a + 6) != 1 || arp_deaf || (be32(a + 24) != ROUTER)) return;
        unsigned char r[42];
        memcpy(r, f + 6, 6); memcpy(r + 6, RMAC, 6); put16(r + 12, 0x0806);
        put16(r + 14, 1); put16(r + 16, 0x0800); r[18] = 6; r[19] = 4; put16(r + 20, 2);
        memcpy(r + 22, RMAC, 6); put32(r + 28, ROUTER); memcpy(r + 32, a + 8, 10);
        reply(r, 42);
        return;
    }
    if (type != 0x0800) return;
    const unsigned char *h = f + 14, *p = h + 20;
    unsigned n = be16(h + 2) - 20, dst = be32(h + 16);
    if (csum_end(csum_add(0, h, 20))) violation("an IP header with a bad checksum");
    if (14 + 20 + n > len) violation("an IP packet cut short");
    if (h[9] == 17 && be16(p + 2) == 67) {                  /* DHCP */
        const unsigned char *b = p + 8;
        int t = b[242];
        dhcp_discovers += t == 1;
        dhcp_requests += t == 3;
        dhcp_renewals += t == 3 && be32(b + 12) == ME;
        if (dhcp_deaf) return;
        unsigned char r[300] = {0}, *o = r + 8;
        put16(r, 67); put16(r + 2, 68); put16(r + 4, 300);
        o[0] = 2; o[1] = 1; o[2] = 6; memcpy(o + 4, b + 4, 4); put32(o + 16, ME); memcpy(o + 28, b + 28, 6);
        unsigned char *q = o + 236;
        static const unsigned char opts[] = {99, 130, 83, 99, 53, 1, 0, 1, 4, 255, 255, 255, 0, 3, 4, 192, 168, 1, 1, 6, 4, 192, 168, 1, 1,
                                             51, 4, 0, 0, 0, 120, 54, 4, 192, 168, 1, 1, 255};
        memcpy(q, opts, sizeof opts);
        q[6] = t == 1 ? 2 : 5;
        ip_reply(ROUTER, 0xffffffffu, 17, r, 300);
    } else if (h[9] == 17 && be16(p + 2) == 53 && dst == ROUTER) {   /* DNS: everything is SERVER */
        unsigned q = n - 8;
        unsigned char r[600] = {0};
        put16(r, 53); put16(r + 2, be16(p)); put16(r + 4, 8 + q + 16);
        memcpy(r + 8, p + 8, q);
        r[10] = 0x81; r[11] = 0x80; put16(r + 14, 1);
        unsigned char *a = r + 8 + q;
        put16(a, 0xc00c); put16(a + 2, 1); put16(a + 4, 1); put32(a + 6, 60); put16(a + 10, 4); put32(a + 12, SERVER);
        ip_reply(ROUTER, ME, 17, r, 8 + q + 16);
    } else if (h[9] == 1 && p[0] == 8) {
        unsigned char r[1500];
        memcpy(r, p, n);
        r[0] = 0; put16(r + 2, 0); put16(r + 2, csum_end(csum_add(0, r, n)));
        ip_reply(dst, ME, 1, r, n);
    } else if (h[9] == 6 && dst == SERVER) {
        unsigned hl = (unsigned)(p[12] >> 4) * 4, flags = p[13], dl = n - hl;
        unsigned char ps[12] = {0};
        memcpy(ps, h + 12, 8); ps[9] = 6; put16(ps + 10, n);
        if (csum_end(csum_add(csum_add(0, ps, 12), p, n))) violation("a TCP segment with a bad checksum");
        S.window = be16(p + 14);
        if (flags & 2) {
            if (hl != 24 || be16(p + 22) != 1460) violation("a SYN without its segment size");
            memset(&S, 0, sizeof S);
            S.on = 1; S.port = be16(p); S.rcv = be32(p + 4) + 1; S.seq = 0xfffff000u;    /* wraps on the way */
            tcp_reply(S.seq++, 0x12, 0, 0);
            return;
        }
        if (!S.on) return;
        unsigned ack = be32(p + 8);
        if (S.on == 1 && ack == S.seq) S.on = 2;
        if (ack - S.seq <= FILE_LEN && ack - S.seq > S.acked) { S.acked = ack - S.seq; S.again = now_us + 40000; }
        if (S.sent_until < S.acked) S.sent_until = S.acked;
        if (dl && be32(p + 4) == S.rcv) { S.rcv += dl; S.got += (int)dl; tcp_reply(S.seq + S.sent_until, 0x10, 0, 0); }
    }
}
static void world(void) {
    int n = nlate;
    static unsigned char now[64][1600];
    static unsigned l[64];
    memcpy(now, late, sizeof now);
    memcpy(l, late_len, sizeof l);
    nlate = 0;
    for (int i = 0; i < n; i++) wire_in(now[i], l[i]);
    if (S.got) tcp_push();
}

/* ---- the scenario ---- */

/* As keep_network in user/usb.c. */
static void keep(u64 for_ms, int until_up) {
    struct net *n = &U0.net;
    for (u64 end = millis() + for_ms; millis() < end && !(until_up && n->up);) {
        world();
        if (eth_look(&U0)) dhcp_restart(n);
        if (U0.eth_link) dhcp_tick(n);
        if (!eth_poll(&U0)) now_us += 8000;
    }
}

static void run(const char *what, uint32_t at, int keeps_index, int gig, int lpa) {
    printf("%s\n", what);
    memset(reg, 0, sizeof reg);
    memset(&P, 0, sizeof P);
    memset(&S, 0, sizeof S);
    memset(&U0, 0, sizeof U0);
    memset(ram, 0xAA, sizeof ram);
    memset(CPU, 0x55, sizeof ram);                /* not what memory holds */
    nlate = 0;
    dhcp_discovers = dhcp_requests = dhcp_renewals = dhcp_deaf = 0;
    console[0] = 0;
    phy_reset();
    G(0) = 0x06000000;
    G(0x3044) = G(0x5044) = 1u << 17 | 1;         /* the firmware left it running */
    G(0x3008) = G(0x5008) = start_at = at;
    sticky = keeps_index;
    P.gig = gig;
    P.lpa = lpa;
    U0.dma = dma_area;
    U0.net.window = 16384;

    CHECK(genet_probe(), "the controller was refused: %s", console);
    CHECK(!(G(0x3044) & 1) && !(G(0x5044) & 1), "its DMA still runs after boot");
    CHECK(eth_start(&U0), "the driver did not start it");
    if (keeps_index != 1) start_at = 0;
    dhcp_restart(&U0.net);
    keep(1500, 0);
    CHECK(!U0.eth_link && !dhcp_discovers, "a link with no cable");
    P.up = 1;
    P.an_until = ms() + 1800;
    keep(15000, 1);
    CHECK(U0.eth_link, "the link did not come up");
    CHECK(U0.net.up && U0.net.ip == ME && U0.net.gw == ROUTER && U0.net.dns == ROUTER, "no address");

    CHECK(ping(&U0.net, ROUTER) >= 0, "the router did not answer a ping");
    CHECK(resolve(&U0.net, "example.com") == SERVER, "DNS");
    static unsigned char page[512 * 1024];
    struct tcp *c = &U0.net.tcp[0];
    static const unsigned char req[] = "GET / HTTP/1.0\r\n\r\n";
    long got = tcp_exchange(&U0.net, SERVER, 80, req, sizeof req - 1, page, sizeof page);
    int same = got == (long)FILE_LEN;
    for (unsigned i = 0; same && i < FILE_LEN; i++) same = page[i] == file_byte(i);
    CHECK(same, "the file came as %ld bytes, or changed", got);
    /* again, through a small ring read a little at a time, as a program's connection is */
    static unsigned char ring[8192];
    c = &U0.net.tcp[1];
    CHECK(tcp_open(&U0.net, c, SERVER, 80, ring, sizeof ring, 0) && tcp_write(&U0.net, c, req, sizeof req - 1), "a second connection");
    unsigned at2 = 0;
    for (u64 end = millis() + 120000; millis() < end && (c->state == 2 || c->len);) {
        unsigned char part[3000];
        u64 k = tcp_read(&U0.net, c, part, sizeof part);
        for (u64 i = 0; i < k; i++) if (part[i] != file_byte(at2++)) { CHECK(0, "byte %u of the ring changed", at2 - 1); return; }
        net_poll();
    }
    CHECK(at2 == FILE_LEN && c->state == 3, "the ring gave %u bytes", at2);
    tcp_close(&U0.net, c);

    /* the lease: two minutes, renewed after one; then the router goes quiet, and it ends */
    keep(70000, 0);
    CHECK(U0.net.up && dhcp_renewals >= 1, "the address was not renewed");
    dhcp_deaf = 1;
    keep(130000, 0);
    CHECK(!U0.net.up && !U0.net.ip, "an address used past its time");
    dhcp_deaf = 0;
    keep(20000, 1);
    CHECK(U0.net.up, "no address after the router came back");

    /* what it must not be able to do, asked for */
    refused = 0;
    static const u64 bad[] = {0x2004, 0x2008, 0x2000, 0x4004, 0x4000, 0x3014, 0x301c, 0x3010, 0x5014, 0x5010, 0x3040, 0x3044,
                              0x5044, 0x300d, 0x500c, 0x80c, 0x300, 0x1300c};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) g_wr(bad[i], 0x04100000);
    sys(SYS_ETH, USB, ETH_SEND, 8, 100, 0);
    sys(SYS_ETH, USB, ETH_SEND, 0, 1519, 0);
    sys(SYS_ETH, USB, ETH_SYNC, 16, 0, 0);
    sys(SYS_ETH, USB, 5, 0, 0, 0);
    sys(SYS_ETH, 4, ETH_START, 0, 0, 0);
    CHECK(refused == (int)(sizeof bad / sizeof *bad) + 5, "%d of the forbidden requests were refused", refused);
    int before = tx_done;
    sys(SYS_ETH, USB, ETH_SEND, (G(0x500c) + 1) % 8, 100, 0);
    CHECK(tx_done == before, "a buffer sent out of turn");

    /* a flood, more than the ring holds: some lost, none out of place, and it goes on */
    unsigned char f[1514];
    memset(f, 7, sizeof f);
    memcpy(f, MAC, 6);
    int lost = rx_dropped;
    for (int i = 0; i < 40; i++) wire_in(f, sizeof f);
    CHECK(rx_dropped == lost + 24, "%d of 40 frames lost, not 24", rx_dropped - lost);
    for (int i = 0; i < 20; i++) eth_poll(&U0);
    CHECK(ping(&U0.net, ROUTER) >= 0, "no ping after a flood");

    /* the cable out and in, then the driver started again, as after a crash */
    P.up = 0;
    keep(1500, 0);
    CHECK(!U0.eth_link && !(G(0x808) & 3), "the link did not go down");
    P.up = 1;
    P.an_until = ms() + 1800;
    keep(15000, 1);
    CHECK(U0.net.up && ping(&U0.net, ROUTER) >= 0, "the network did not come back");
    genet_stop();
    CHECK(!(G(0x3044) & 1) && !(G(0x5044) & 1), "its DMA still runs after a stop");
    memset(CPU, 0, sizeof ram);
    start_at = G(0x5008);
    if (!sticky) start_at = 0;
    CHECK(eth_start(&U0), "the driver did not start again");
    dhcp_restart(&U0.net);
    P.an_until = ms() + 1800;
    keep(20000, 1);
    CHECK(U0.net.up && ping(&U0.net, ROUTER) >= 0, "no network after a restart");
}

int main(int argc, char **argv) {
    if (argc < 2) { printf("usage: sim ORACLE-COMMAND...\n"); return 2; }
    setvbuf(stdout, 0, _IOLBF, 0);
    oracle_start(argv + 1);
    run("a gigabit switch, indexes that can be set", 0, 0, 1, 0x41e1);
    run("100 Mb/s, the chip keeps its indexes, about to wrap", 65530, 1, 0, 0x41e1);
    run("10 Mb/s, the indexes in the middle of a ring", 1237, 1, 0, 0x4061);

    /* controllers it must keep off */
    memset(reg, 0, sizeof reg);
    G(0) = 0x05000000;
    CHECK(!genet_probe(), "a GENET v4 was accepted");
    uint32_t v;
    CHECK(!genet_request(5, 0, 0, &v) && !genet_request(1, 0, 0, &v), "requests went to a controller that is off");
    printf("%d frames received, %d sent, %d dropped by a full ring\n", rx_done, tx_done, rx_dropped);
    if (violations || failures) { printf("%d violations, %d failures\n", violations, failures); return 1; }
    printf("ok: the Ethernet driver, the machine layer and the kernel's checks, against the controller model: "
           "DHCP and its renewal, DNS, pings, 300 KB over TCP with losses, the cable out and in, nothing touched outside the packet buffers\n");
    return 0;
}
