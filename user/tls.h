/* https, for web: TLS 1.2 (BearSSL, third_party/bearssl) over a connection of the network
   service, which carries bytes it cannot read. All of it runs in web's own task.

   Who the other side is, is checked in full: its certificate must name the host, be in date by
   the kernel's clock, and lead, through the certificates it sent, to a root that Mozilla
   trusts. The roots are a file on the card, apps/web/roots.bin (tools/mkroots.py), whose
   SHA-256 is built into web: a file that was changed is refused, whole. There is no "go on
   anyway". The keys come from the kernel's `random`; without it there is no https.

   TLS 1.2 only, with forward secrecy and authenticated encryption only (ECDHE on P-256, P-384
   or P-521; ChaCha20-Poly1305 or AES-GCM). Revocation is not checked. */
#pragma once
#include <bearssl.h>
#include "lib.h"
#include "net.h"
#include "fs.h"
#include "roots.h"

#define ROOTS_FILE "apps/web/roots.bin"
#define TLS_IN BR_SSL_BUFSIZE_INPUT                /* one whole record */
#define TLS_OUT 2048
#define TLS_IDLE_MS 15000                          /* nothing at all for so long: give up */
#define TLS_TOTAL_MS 120000
#define MAX_ANCHORS 3

void *memmove(void *d, const void *s, unsigned long n) {
    unsigned char *a = d;
    const unsigned char *b = s;
    if (a < b) for (unsigned long i = 0; i < n; i++) a[i] = b[i];
    else while (n--) a[n] = b[n];
    return d;
}
int memcmp(const void *a, const void *b, unsigned long n) {
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++) if (*p != *q) return *p - *q;
    return 0;
}
unsigned long strlen(const char *s) { return slen(s); }

/* The certificate checker BearSSL calls: its own "minimal" one, which does all the checking,
   behind one that reads each certificate's issuer as it goes by, and, if that is a root, gets
   the root's key off the card for it. */
struct certs {
    const br_x509_class *vtable;
    br_x509_minimal_context x;
    struct fs_client *fs;
    unsigned char head[1024];                      /* the start of the certificate going by */
    unsigned nhead;
    int looked;
    br_x509_trust_anchor anchor[MAX_ANCHORS];
    unsigned char name[MAX_ANCHORS][256], key[MAX_ANCHORS][520];
    unsigned n;
};

struct tls {
    br_ssl_client_context c;
    struct certs certs;
    struct net_client *net;
    unsigned char *io;                             /* TLS_IN + TLS_OUT bytes */
    u64 conn;                                      /* the service's number for it; 0: none */
    u64 net_code;                                  /* why the network failed, if it did */
    int roots_ok;                                  /* the file's hash was right, once */
};
enum { TLS_OK = 0, TLS_NET = -1, TLS_NO_ROOTS = -2, TLS_NO_CLOCK = -3, TLS_NO_RANDOM = -4, TLS_CUT = -5 };

static unsigned le32(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24; }
static unsigned le16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }

/* The card's bytes from `off` in the roots' file, in the file server's buffer. */
static const unsigned char *roots_at(struct fs_client *fs, u64 off, long need) {
    long got = fs_read_at(fs, ROOTS_FILE, off, 0);
    return got >= need ? (const unsigned char *)fs->buf + FS_DATA_OFF : 0;
}

static int roots_check(struct fs_client *fs) {
    static const unsigned char want[32] = ROOTS_SHA256;
    unsigned char have[32];
    br_sha256_context h;
    br_sha256_init(&h);
    for (u64 off = 0; off < ROOTS_BYTES;) {
        u64 size = 0;
        long got = fs_read_at(fs, ROOTS_FILE, off, &size);
        if (got <= 0 || size != ROOTS_BYTES) return 0;
        br_sha256_update(&h, fs->buf + FS_DATA_OFF, (size_t)got);
        off += (u64)got;
    }
    br_sha256_out(&h, have);
    return !memcmp(want, have, 32);
}

/* Where the DER element at `at` has its content and ends; 0 if that is not in the first `n` bytes. */
static int der(const unsigned char *b, unsigned n, unsigned at, unsigned *start, unsigned *end) {
    if (at + 4 > n) return 0;
    unsigned l = b[at + 1];
    *start = at + 2;
    if (l == 0x81) { l = b[at + 2]; *start = at + 3; }
    else if (l == 0x82) { l = (unsigned)b[at + 2] << 8 | b[at + 3]; *start = at + 4; }
    else if (l > 0x7f) return 0;
    *end = *start + l;
    return 1;
}

/* The roots named `name`, off the card: each becomes one the checker trusts. */
static void add_roots(struct certs *k, const unsigned char *name, unsigned len) {
    unsigned char h[32];
    br_sha256_context c;
    br_sha256_init(&c);
    br_sha256_update(&c, name, len);
    br_sha256_out(&c, h);
    const unsigned char *b = roots_at(k->fs, 0, 16);
    unsigned count = b ? le32(b + 8) : 0;
    for (unsigned i = 0; i < count && k->n < MAX_ANCHORS; i++) {
        b = roots_at(k->fs, 16 + 40UL * i, 40);
        if (!b) return;
        int order = memcmp(b, h, 32);
        if (order > 0) return;
        if (order) {                               /* on, through what this read brought */
            unsigned j = 1;
            while (i + j < count && 40 * (j + 1) <= FS_CHUNK && memcmp(b + 40 * j, h, 32) < 0) j++;
            i += j - 1;
            continue;
        }
        b = roots_at(k->fs, le32(b + 32), 8);
        if (!b) return;
        unsigned nl = le16(b), kind = b[2], curve = b[3], al = le16(b + 4), bl = le16(b + 6), n = k->n;
        for (unsigned j = 0; j < n; j++)           /* already there, from a certificate before */
            if (k->anchor[j].dn.len == nl && !memcmp(k->name[j], b + 8, nl) && !memcmp(k->key[j], b + 8 + nl, al)) return;
        if (nl > sizeof k->name[n] || al + bl > sizeof k->key[n]) return;
        memcpy(k->name[n], b + 8, nl);
        memcpy(k->key[n], b + 8 + nl, al + bl);
        br_x509_trust_anchor *a = &k->anchor[n];
        a->dn.data = k->name[n];
        a->dn.len = nl;
        a->flags = BR_X509_TA_CA;
        if (kind == 1) {
            a->pkey.key_type = BR_KEYTYPE_RSA;
            a->pkey.key.rsa.n = k->key[n];
            a->pkey.key.rsa.nlen = al;
            a->pkey.key.rsa.e = k->key[n] + al;
            a->pkey.key.rsa.elen = bl;
        } else {
            a->pkey.key_type = BR_KEYTYPE_EC;
            a->pkey.key.ec.curve = (int)curve;
            a->pkey.key.ec.q = k->key[n];
            a->pkey.key.ec.qlen = al;
        }
        k->x.trust_anchors_num = ++k->n;
    }
}

/* Has enough of the certificate gone by to read its issuer? Certificate, TBSCertificate, the
   version if it is there, the serial number, the algorithm, then the issuer. */
static void look(struct certs *k) {
    unsigned at, end;
    const unsigned char *b = k->head;
    if (k->looked || !der(b, k->nhead, 0, &at, &end) || !der(b, k->nhead, at, &at, &end)) return;
    for (int skip = b[at] == 0xa0 ? 3 : 2; skip; skip--) {
        unsigned s;
        if (!der(b, k->nhead, at, &s, &end)) return;
        at = end;
    }
    unsigned s;
    if (!der(b, k->nhead, at, &s, &end) || end > k->nhead) return;
    k->looked = 1;
    add_roots(k, b + at, end - at);
}

#define CERTS(ctx) ((struct certs *)(void *)(ctx))
static void x_start_chain(const br_x509_class **c, const char *name) {
    struct certs *k = CERTS(c);
    k->x.trust_anchors_num = k->n = 0;
    k->x.vtable->start_chain(&k->x.vtable, name);
}
static void x_start_cert(const br_x509_class **c, uint32_t len) {
    struct certs *k = CERTS(c);
    k->nhead = 0;
    k->looked = 0;
    k->x.vtable->start_cert(&k->x.vtable, len);
}
static void x_append(const br_x509_class **c, const unsigned char *b, size_t n) {
    struct certs *k = CERTS(c);
    for (size_t i = 0; i < n && k->nhead < sizeof k->head; i++) k->head[k->nhead++] = b[i];
    look(k);                                       /* before the checker needs it, at the end */
    k->x.vtable->append(&k->x.vtable, b, n);
}
static void x_end_cert(const br_x509_class **c) { struct certs *k = CERTS(c); k->x.vtable->end_cert(&k->x.vtable); }
static unsigned x_end_chain(const br_x509_class **c) { struct certs *k = CERTS(c); return k->x.vtable->end_chain(&k->x.vtable); }
static const br_x509_pkey *x_get_pkey(const br_x509_class *const *c, unsigned *u) {
    const struct certs *k = (const struct certs *)(const void *)c;
    return k->x.vtable->get_pkey(&k->x.vtable, u);
}

static void tls_setup(struct tls *t) {
    static const uint16_t suites[] = {
        BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256, BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384, BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384};
    static const br_x509_class vt = {sizeof(struct certs), x_start_chain, x_start_cert, x_append, x_end_cert, x_end_chain, x_get_pkey};
    br_ssl_engine_context *e = &t->c.eng;
    struct certs *k = &t->certs;
    br_ssl_client_zero(&t->c);
    br_ssl_engine_set_versions(e, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_suites(e, suites, sizeof suites / sizeof suites[0]);
    br_ssl_engine_set_rsavrfy(e, br_rsa_i31_pkcs1_vrfy);
    br_ssl_engine_set_ec(e, &br_ec_prime_i31);
    br_ssl_engine_set_ecdsa(e, br_ecdsa_i31_vrfy_asn1);
    br_x509_minimal_init(&k->x, &br_sha256_vtable, k->anchor, 0);
    br_x509_minimal_set_rsa(&k->x, br_rsa_i31_pkcs1_vrfy);
    br_x509_minimal_set_ecdsa(&k->x, &br_ec_prime_i31, br_ecdsa_i31_vrfy_asn1);
    static const br_hash_class *const hashes[] = {&br_sha256_vtable, &br_sha384_vtable, &br_sha512_vtable};
    for (int i = 0; i < 3; i++) {
        br_ssl_engine_set_hash(e, br_sha256_ID + i, hashes[i]);
        br_x509_minimal_set_hash(&k->x, br_sha256_ID + i, hashes[i]);
    }
    br_ssl_engine_set_prf_sha256(e, br_tls12_sha256_prf);
    br_ssl_engine_set_prf_sha384(e, br_tls12_sha384_prf);
    br_ssl_engine_set_gcm(e, &br_sslrec_in_gcm_vtable, &br_sslrec_out_gcm_vtable);
    br_ssl_engine_set_aes_ctr(e, &br_aes_ct64_ctr_vtable);
    br_ssl_engine_set_ghash(e, br_ghash_ctmul64);
    br_ssl_engine_set_chapol(e, &br_sslrec_in_chapol_vtable, &br_sslrec_out_chapol_vtable);
    br_ssl_engine_set_chacha20(e, br_chacha20_ct_run);
    br_ssl_engine_set_poly1305(e, br_poly1305_ctmul_run);
    k->vtable = &vt;
    k->n = 0;
    br_ssl_engine_set_x509(e, &k->vtable);
}

static void tls_close(struct tls *t) {
    if (t->conn) net_call(t->net, NET_CLOSE, t->conn, 0);
    t->conn = 0;
}

/* Send `req` to `hostport` (host:port; `host` is what the certificate must name) and hand each
   piece of the answer to `take`, until it returns 0 or the other side is done. TLS_OK, one of
   the codes above, or BearSSL's error number. */
static int tls_get(struct tls *t, const char *host, const char *hostport, const char *req, u64 reqlen,
                   int (*take)(void *, const unsigned char *, size_t), void *arg) {
    br_ssl_engine_context *e = &t->c.eng;
    t->net_code = NET_OK;
    if (!t->roots_ok && !(t->roots_ok = roots_check(t->certs.fs))) return TLS_NO_ROOTS;
    struct res now = sys0(SYS_TIME);
    u64 unix_s = now.x[6];
    if (now.status != OK || !unix_s) return TLS_NO_CLOCK;
    tls_setup(t);
    br_x509_minimal_set_time(&t->certs.x, (uint32_t)(unix_s / 86400 + 719528), (uint32_t)(unix_s % 86400));
    br_ssl_engine_set_buffers_bidi(e, t->io, TLS_IN, t->io + TLS_IN, TLS_OUT);
    for (int i = 0; i < 2; i++) {
        struct res r = sys0(SYS_RANDOM);
        if (r.status != OK) return TLS_NO_RANDOM;
        br_ssl_engine_inject_entropy(e, &r.x[1], 5 * sizeof r.x[1]);
        for (int j = 1; j < 6; j++) ((volatile u64 *)r.x)[j] = 0;
    }
    if (!br_ssl_client_reset(&t->c, host, 0)) return br_ssl_engine_last_error(e);

    struct res o = net_call(t->net, NET_OPEN, 0, hostport);
    if (o.x[1] != NET_OK) { t->net_code = o.x[1]; return TLS_NET; }
    t->conn = o.x[2];
    int result = TLS_OK, eof = 0;
    u64 start = millis(), last = start, sent = 0;
    for (;;) {
        unsigned st = br_ssl_engine_current_state(e);
        size_t len;
        unsigned char *b;
        if (st == BR_SSL_CLOSED) { result = br_ssl_engine_last_error(e); break; }
        if (st & BR_SSL_SENDREC) {
            b = br_ssl_engine_sendrec_buf(e, &len);
            if (len > NET_SEND_MAX) len = NET_SEND_MAX;
            for (size_t i = 0; i < len; i++) t->net->buf[NET_DATA_OFF + i] = (char)b[i];
            struct res r = net_call(t->net, NET_SEND, t->conn | len << 8, "");
            if (r.x[1] != NET_OK) { t->net_code = r.x[1]; result = TLS_NET; break; }
            br_ssl_engine_sendrec_ack(e, len);
            last = millis();
            continue;
        }
        if (st & BR_SSL_RECVAPP) {
            b = br_ssl_engine_recvapp_buf(e, &len);
            int more = take(arg, b, len);
            br_ssl_engine_recvapp_ack(e, len);
            if (!more) break;
            continue;
        }
        if ((st & BR_SSL_SENDAPP) && sent < reqlen) {
            b = br_ssl_engine_sendapp_buf(e, &len);
            if (len > reqlen - sent) len = reqlen - sent;
            memcpy(b, req + sent, len);
            br_ssl_engine_sendapp_ack(e, len);
            sent += len;
            if (sent == reqlen) br_ssl_engine_flush(e, 0);
            continue;
        }
        if (st & BR_SSL_RECVREC) {
            if (eof) { result = TLS_CUT; break; }      /* closed without TLS's own goodbye */
            b = br_ssl_engine_recvrec_buf(e, &len);
            if (len > NET_CHUNK) len = NET_CHUNK;
            struct res r = net_call(t->net, NET_RECV, t->conn | len << 8, "");
            if (r.x[1] != NET_OK) { t->net_code = r.x[1]; result = TLS_NET; break; }
            u64 got = r.x[2], now_ms = millis();
            if (got > len) { result = TLS_NET; break; }
            if (got) {
                memcpy(b, net_data(t->net), got);
                br_ssl_engine_recvrec_ack(e, got);
                last = now_ms;
            } else if (r.x[3]) eof = 1;
            else if (now_ms - last > TLS_IDLE_MS || now_ms - start > TLS_TOTAL_MS) {
                t->net_code = NET_NO_ANSWER;
                result = TLS_NET;
                break;
            } else sleep_ms(1);
        }
    }
    tls_close(t);
    return result;
}

static const char *tls_why(struct tls *t, int r) {
    (void)t;
    return r == TLS_NO_ROOTS ? "the list of root certificates (apps/web/roots.bin) is missing or was changed"
         : r == TLS_NO_CLOCK ? "https needs the time: no time server has answered yet"
         : r == TLS_NO_RANDOM ? "https needs random numbers, and the hardware gives none"
         : r == TLS_CUT ? "the connection was cut"
         : r == BR_ERR_X509_NOT_TRUSTED ? "NOT SAFE: nobody trusted vouches for this server"
         : r == BR_ERR_X509_BAD_SERVER_NAME ? "NOT SAFE: this server's certificate is for another name"
         : r == BR_ERR_X509_EXPIRED ? "NOT SAFE: the server's certificate is out of date (or the clock is wrong)"
         : r >= BR_ERR_X509_INVALID_VALUE && r <= BR_ERR_X509_NOT_TRUSTED ? "NOT SAFE: the server's certificate is not valid"
         : r >= BR_ERR_RECV_FATAL_ALERT || r == BR_ERR_UNSUPPORTED_VERSION ? "the server does not speak TLS 1.2 as web does"
         : "https failed";
}
