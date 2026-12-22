/* Random numbers, for the `random` system call: the BCM2711's hardware generator (an RNG200),
 * whose words SHA-256 mixes into a 32-byte state, so what comes out does not depend on every
 * hardware bit being fair, and an old state cannot be worked out from a later one.
 *
 * The generator's registers and settings follow Linux (drivers/char/hw_random/iproc-rng200.c,
 * with the settings of the Raspberry Pi's kernel for this chip): the first 262144 bits it
 * makes are less random and are thrown away, which its bit counter and threshold do.
 * QEMU's raspi4b has no such device, so there the seed comes from the host's /dev/urandom,
 * through semihosting. With no entropy there is no answer: never a weaker one. */
#include "arch.h"

#define RNG 0xFE104000UL
#define RNG_CTRL 0x00
#define RNG_BITS 0x0c
#define RNG_BITS_MIN 0x10
#define RNG_DATA 0x20
#define RNG_FIFO 0x24
#define RBGEN 0x1fffu
#define SEED_WORDS 16                 /* 512 bits before the first answer */

static uint8_t state[32];
static uint64_t counter;
static int seeded;

#ifdef LEANOS_QEMU
static uint64_t semihost(uint64_t op, const void *block) {
    register uint64_t x0 __asm__("x0") = op;
    register const void *x1 __asm__("x1") = block;
    __asm__ volatile("hlt #0xf000" : "+r"(x0) : "r"(x1) : "memory");
    return x0;
}
static int host_seed(uint32_t w[SEED_WORDS]) {
    static const char path[] = "/dev/urandom";
    const uint64_t open[3] = {(uint64_t)path, 1 /* rb */, sizeof path - 1};
    uint64_t h = semihost(0x01, open);
    if (h == ~0UL) return 0;
    const uint64_t read[3] = {h, (uint64_t)w, 4 * SEED_WORDS};
    uint64_t left = semihost(0x06, read);
    semihost(0x02, &h);
    return left == 0;
}
#endif

/* Up to `n` words from the hardware, waiting at most `us` for all of them: how many came. */
static int hw_words(uint32_t *w, int n, uint64_t us) {
    if (!(mmio_r32(RNG + RNG_CTRL) & RBGEN)) {
        mmio_w32(RNG + RNG_BITS_MIN, 0x40000);
        mmio_w32(RNG + RNG_FIFO, 2u << 8);
        mmio_w32(RNG + RNG_CTRL, 3u << 13 | RBGEN);
    }
    int got = 0;
    for (uint64_t d = deadline_us(us); got < n;) {
        if (mmio_r32(RNG + RNG_BITS) > 16 && (mmio_r32(RNG + RNG_FIFO) & 0xff)) w[got++] = mmio_r32(RNG + RNG_DATA);
        else if (passed(d)) break;
    }
    return got;
}

static void hash(uint32_t out[8], uint8_t what, const void *more, uint64_t n) {
    struct sha256 h;
    sha256_init(&h);
    sha256_update(&h, &what, 1);
    sha256_update(&h, state, sizeof state);
    sha256_update(&h, &counter, sizeof counter);
    if (n) sha256_update(&h, more, n);
    sha256_final(&h, out);
}

/* Start the generator at boot, so it is ready by the time anyone asks. */
void rng_start(int qemu) {
    if (!qemu) {
        uint32_t w;
        hw_words(&w, 1, 0);
    }
}

/* Five numbers below 2^48: 1, or 0 if the hardware gave nothing to start from. */
int rng_numbers(uint64_t v[5], int qemu) {
    uint32_t w[SEED_WORDS], out[8];
    int n = 0;
    if (!seeded) {
#ifdef LEANOS_QEMU
        if (qemu && host_seed(w)) n = SEED_WORDS;
#endif
        if (!qemu) n = hw_words(w, SEED_WORDS, 2000000);
        if (n < SEED_WORDS) return 0;
        /* A generator stuck on one value is no generator. */
        int same = 1;
        for (int i = 1; i < n; i++) same &= w[i] == w[0];
        if (same) return 0;
        seeded = 1;
    } else if (!qemu) n = hw_words(w, 4, 0);         /* whatever is waiting */
    uint64_t now = timer_now();
    counter++;
    hash(out, 0, &now, sizeof now);
    memcpy(state, out, sizeof state);
    hash(out, 1, w, 4 * (uint64_t)n);
    memcpy(state, out, sizeof state);
    hash(out, 2, 0, 0);
    const uint8_t *b = (const uint8_t *)out;
    for (int i = 0; i < 5; i++) {
        v[i] = 0;
        for (int k = 0; k < 6; k++) v[i] = v[i] << 8 | b[6 * i + k];
    }
    hash(out, 3, 0, 0);                              /* what was handed out cannot be made again */
    memcpy(state, out, sizeof state);
    return 1;
}
