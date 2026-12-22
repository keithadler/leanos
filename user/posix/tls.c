/* https for C programs written for Unix (user/posix/tls.h).

   Who the other side is, is checked in full: its certificate must name the host, be in date by
   the kernel's clock, and lead, through the certificates it sent, to a root that Mozilla
   trusts. The roots are a file in the program's folder on the card (tools/mkroots.py), whose
   SHA-256 is built into the program: a file that was changed is refused, whole. There is no "go
   on anyway". The keys come from the kernel's `random`; without it there is no https.

   TLS 1.2 only, with forward secrecy and authenticated encryption only (ECDHE on P-256, P-384
   or P-521; ChaCha20-Poly1305 or AES-GCM). Revocation is not checked. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>
#include <bearssl.h>
#include "tls.h"
#include "roots.h"

#define OUT 2048                                   /* the most sent as one record */
#define IDLE_MS 15000                              /* nothing at all for so long: give up */
#define MAX_ANCHORS 3
enum { CUT = -1, STOPPED = -2, NO_ROOTS = -3, NO_CLOCK = -4, NO_RANDOM = -5, SILENT = -6 };

/* The certificate checker BearSSL calls: its own "minimal" one, which does all the checking,
   behind one that reads each certificate's issuer as it goes by, and, if that is a root, gets
   the root's key off the card for it. */
struct certs {
    const br_x509_class *vtable;
    br_x509_minimal_context x;
    int roots;                                     /* the roots' file, open */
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
    int fd, wrong;                                 /* wrong: one of the codes above, or 0 */
    unsigned char io[BR_SSL_BUFSIZE_INPUT + OUT];  /* one whole record in, one out */
};

__attribute__((weak)) int tls_stop(void) { return 0; }

static unsigned le32(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24; }
static unsigned le16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }

static int roots_at(int fd, unsigned long off, void *b, size_t n) {
    return lseek(fd, (off_t)off, SEEK_SET) == (off_t)off && read(fd, b, n) == (ssize_t)n;
}

/* The roots' file, open, once its hash is right; or -1. */
static int roots_open(void) {
    static const unsigned char want[32] = ROOTS_SHA256;
    static unsigned char b[4096];
    unsigned char have[32];
    br_sha256_context h;
    unsigned long size = 0;
    int fd = open(tls_roots_file, O_RDONLY);
    if (fd < 0) return -1;
    br_sha256_init(&h);
    for (ssize_t n; (n = read(fd, b, sizeof b)) > 0; size += (unsigned long)n) br_sha256_update(&h, b, (size_t)n);
    br_sha256_out(&h, have);
    if (size == ROOTS_BYTES && !memcmp(want, have, 32)) return fd;
    close(fd);
    return -1;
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

/* The roots named `name`, off the card: each becomes one the checker trusts. The file is a
   16-byte head with their number at 8, then 40 bytes for each in the order of its name's hash
   (the hash, and where its key is), then the names and keys. */
static void add_roots(struct certs *k, const unsigned char *name, unsigned len) {
    unsigned char want[32], b[40];
    br_sha256_context c;
    br_sha256_init(&c);
    br_sha256_update(&c, name, len);
    br_sha256_out(&c, want);
    if (!roots_at(k->roots, 0, b, 16)) return;
    unsigned count = le32(b + 8), lo = 0, hi = count;
    while (lo < hi) {                              /* the first that is not before it */
        unsigned mid = lo + (hi - lo) / 2;
        if (!roots_at(k->roots, 16 + 40UL * mid, b, 40)) return;
        if (memcmp(b, want, 32) < 0) lo = mid + 1;
        else hi = mid;
    }
    for (; lo < count && k->n < MAX_ANCHORS; lo++) {
        if (!roots_at(k->roots, 16 + 40UL * lo, b, 40) || memcmp(b, want, 32)) return;
        unsigned long at = le32(b + 32);
        unsigned char h[8];
        unsigned n = k->n;
        if (!roots_at(k->roots, at, h, 8)) return;
        unsigned nl = le16(h), kind = h[2], curve = h[3], al = le16(h + 4), bl = le16(h + 6);
        if (nl > sizeof k->name[n] || al + bl > sizeof k->key[n]) return;
        if (!roots_at(k->roots, at + 8, k->name[n], nl) || !roots_at(k->roots, at + 8 + nl, k->key[n], al + bl)) return;
        int have = 0;                              /* already, from a certificate before */
        for (unsigned j = 0; j < n; j++)
            have |= k->anchor[j].dn.len == nl && !memcmp(k->name[j], k->name[n], nl) && !memcmp(k->key[j], k->key[n], al);
        if (have) continue;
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
    if (k->looked || !der(b, k->nhead, 0, &at, &end) || !der(b, k->nhead, at, &at, &end) || at >= k->nhead) return;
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

static void setup(struct tls *t) {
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

/* Move records between the socket and BearSSL until it is in one of the states `want`: 1; or 0
   when it is closed (t->wrong, or BearSSL's error, says why). */
static int pump(struct tls *t, unsigned want) {
    br_ssl_engine_context *e = &t->c.eng;
    int idle = 0;
    while (!t->wrong) {
        unsigned st = br_ssl_engine_current_state(e);
        size_t len;
        unsigned char *b;
        if (st == BR_SSL_CLOSED) return 0;
        if (st & BR_SSL_SENDREC) {
            b = br_ssl_engine_sendrec_buf(e, &len);
            ssize_t n = write(t->fd, b, len);
            if (n <= 0) { t->wrong = CUT; break; }
            br_ssl_engine_sendrec_ack(e, (size_t)n);
            continue;
        }
        if (st & want) return 1;
        if (!(st & BR_SSL_RECVREC)) return 0;      /* bytes that nobody read yet */
        struct pollfd p = {.fd = t->fd, .events = POLLIN};
        int hit = poll(&p, 1, 100);
        if (tls_stop()) { t->wrong = STOPPED; break; }
        if (hit < 0) { t->wrong = CUT; break; }
        if (!hit) {
            if ((idle += 100) >= IDLE_MS) t->wrong = SILENT;
            continue;
        }
        b = br_ssl_engine_recvrec_buf(e, &len);
        ssize_t n = read(t->fd, b, len);
        if (n < 0 && errno == EAGAIN) continue;
        if (n <= 0) { t->wrong = CUT; break; }     /* closed without TLS's own goodbye */
        idle = 0;
        br_ssl_engine_recvrec_ack(e, (size_t)n);
    }
    return 0;
}

static const char *reason(struct tls *t) {
    int r = t->wrong ? t->wrong : br_ssl_engine_last_error(&t->c.eng);
    return r == NO_ROOTS ? "the list of root certificates (roots.bin) is missing or was changed"
         : r == NO_CLOCK ? "https needs the time: no time server has answered yet"
         : r == NO_RANDOM ? "https needs random numbers, and the hardware gives none"
         : r == STOPPED ? "stopped"
         : r == SILENT ? "the server does not answer"
         : r == CUT ? "the connection was cut"
         : r == BR_ERR_X509_NOT_TRUSTED ? "NOT SAFE: nobody trusted vouches for this server"
         : r == BR_ERR_X509_BAD_SERVER_NAME ? "NOT SAFE: this server's certificate is for another name"
         : r == BR_ERR_X509_EXPIRED ? "NOT SAFE: the server's certificate is out of date (or the clock is wrong)"
         : r >= BR_ERR_X509_INVALID_VALUE && r <= BR_ERR_X509_NOT_TRUSTED ? "NOT SAFE: the server's certificate is not valid"
         : r >= BR_ERR_RECV_FATAL_ALERT || r == BR_ERR_UNSUPPORTED_VERSION ? "the server does not speak TLS 1.2 with strong encryption"
         : "https failed";
}

struct tls *tls_open(int fd, const char *host, const char **why) {
    static int roots = -1;
    struct tls *t = calloc(1, sizeof *t);
    if (!t) { *why = "out of memory"; return 0; }
    br_ssl_engine_context *e = &t->c.eng;
    unsigned char seed[64];
    time_t now = time(0);
    t->fd = fd;
    setup(t);
    if (roots < 0) roots = roots_open();
    t->certs.roots = roots;
    if (roots < 0) t->wrong = NO_ROOTS;
    else if (now < 1700000000) t->wrong = NO_CLOCK;       /* counts from the start until a time server has said */
    else if (getrandom(seed, sizeof seed, 0) != sizeof seed) t->wrong = NO_RANDOM;
    else {
        br_x509_minimal_set_time(&t->certs.x, (uint32_t)(now / 86400 + 719528), (uint32_t)(now % 86400));
        br_ssl_engine_set_buffers_bidi(e, t->io, BR_SSL_BUFSIZE_INPUT, t->io + BR_SSL_BUFSIZE_INPUT, OUT);
        br_ssl_engine_inject_entropy(e, seed, sizeof seed);
        explicit_bzero(seed, sizeof seed);
        if (br_ssl_client_reset(&t->c, host, 0) && pump(t, BR_SSL_SENDAPP)) return t;
    }
    *why = reason(t);
    tls_free(t);
    return 0;
}

long tls_read(struct tls *t, void *b, size_t n) {
    size_t len;
    if (!n) return 0;
    if (!pump(t, BR_SSL_RECVAPP))
        return t->wrong == STOPPED ? -2 : t->wrong || br_ssl_engine_last_error(&t->c.eng) ? -1 : 0;
    unsigned char *from = br_ssl_engine_recvapp_buf(&t->c.eng, &len);
    if (len > n) len = n;
    memcpy(b, from, len);
    br_ssl_engine_recvapp_ack(&t->c.eng, len);
    return (long)len;
}

long tls_write(struct tls *t, const void *b, size_t n) {
    for (size_t done = 0; done < n;) {
        size_t len;
        if (!pump(t, BR_SSL_SENDAPP)) return t->wrong == STOPPED ? -2 : -1;
        unsigned char *to = br_ssl_engine_sendapp_buf(&t->c.eng, &len);
        if (len > n - done) len = n - done;
        memcpy(to, (const char *)b + done, len);
        br_ssl_engine_sendapp_ack(&t->c.eng, len);
        done += len;
    }
    br_ssl_engine_flush(&t->c.eng, 0);
    pump(t, BR_SSL_SENDAPP | BR_SSL_RECVAPP);
    return t->wrong ? t->wrong == STOPPED ? -2 : -1 : (long)n;
}

void tls_free(struct tls *t) {
    explicit_bzero(t, sizeof *t);
    free(t);
}
