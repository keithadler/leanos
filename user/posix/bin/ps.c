/* ps: every program slot, and what the kernel says of it. */
#include <stdio.h>
/* SYS_BOOTINFO (user/lib.h): x1 = 1 verified at boot, 2 refused, 3 from the card; x4 = 1 running, 2 stopped */
static long info(long slot, long *how, long *hash) {
    register long x0 __asm__("x0") = slot, x1 __asm__("x1") = 0, x2 __asm__("x2") = 0, x3 __asm__("x3") = 0, x4 __asm__("x4") = 0;
    register long x8 __asm__("x8") = 14;      /* SYS_BOOTINFO */
    __asm__ volatile("svc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4) : "r"(x8) : "x5", "x6", "x7", "memory");
    *how = x1;
    *hash = x2;
    return x0 ? -1 : x4;
}
int main(void) {
    static const char *const names[] = {"proc", "display", "mallory", "carol", "input", "terminal", "settings", "security", "fs",
                                        "files", "", "", "", "", "", "", "apps", "usb"};
    puts("SLOT NAME      STATE    MEASURED");
    for (long k = 0, how, hash, state; k < 18 && (state = info(k, &how, &hash)) >= 0; k++) {
        if (state != 1 && state != 2) continue;
        printf("%4ld %-9s %-8s %08lx\n", k, names[k][0] ? names[k] : "(card)", state == 1 ? "running" : "stopped", hash & 0xffffffff);
    }
    return 0;
}
