/* fpregs: the floating-point registers and TPIDR_EL0 are each program's own. test/fpregs.sh
   runs two copies on the emulated Pi's cores with other programs busy. It looks at what it
   was started with (all zero, or something of another program's leaked in), fills them with
   a pattern made from its slot, and checks them again and again across system calls, sleeps
   and timer ticks. */
#include "../lib.h"

#define FPCR "S3_3_C4_C4_0"     /* by number: the build keeps the compiler off floating point */
#define FPSR "S3_3_C4_C4_1"

__attribute__((noinline)) static void load(const u64 *q, u64 tp) {
    __asm__ volatile(
        ".arch_extension simd\n ldp q0, q1, [%0]\n ldp q2, q3, [%0, #32]\n ldp q4, q5, [%0, #64]\n ldp q6, q7, [%0, #96]\n"
        "ldp q8, q9, [%0, #128]\n ldp q10, q11, [%0, #160]\n ldp q12, q13, [%0, #192]\n ldp q14, q15, [%0, #224]\n"
        "ldp q16, q17, [%0, #256]\n ldp q18, q19, [%0, #288]\n ldp q20, q21, [%0, #320]\n ldp q22, q23, [%0, #352]\n"
        "ldp q24, q25, [%0, #384]\n ldp q26, q27, [%0, #416]\n ldp q28, q29, [%0, #448]\n ldp q30, q31, [%0, #480]\n"
        "msr tpidr_el0, %1\n msr " FPCR ", %2\n msr " FPSR ", %3" ::"r"(q), "r"(tp), "r"(q[64]), "r"(q[65]));
}
__attribute__((noinline)) static void store(u64 *q, u64 *tp) {
    __asm__ volatile(
        ".arch_extension simd\n stp q0, q1, [%1]\n stp q2, q3, [%1, #32]\n stp q4, q5, [%1, #64]\n stp q6, q7, [%1, #96]\n"
        "stp q8, q9, [%1, #128]\n stp q10, q11, [%1, #160]\n stp q12, q13, [%1, #192]\n stp q14, q15, [%1, #224]\n"
        "stp q16, q17, [%1, #256]\n stp q18, q19, [%1, #288]\n stp q20, q21, [%1, #320]\n stp q22, q23, [%1, #352]\n"
        "stp q24, q25, [%1, #384]\n stp q26, q27, [%1, #416]\n stp q28, q29, [%1, #448]\n stp q30, q31, [%1, #480]\n"
        "mrs %0, tpidr_el0" : "=&r"(*tp) : "r"(q) : "memory");
    __asm__ volatile("mrs %0, " FPCR "\n mrs %1, " FPSR : "=r"(q[64]), "=r"(q[65]));
}

__attribute__((section(".text.start"))) void _start(void) {
    u64 *want = (u64 *)DATA, *got = want + 80, tp;
    struct line l = {.n = 0};
    store(got, &tp);
    int clean = tp == 0;
    for (int i = 0; i < 66; i++) if (got[i]) clean = 0;
    u64 me = sys0(SYS_WHOAMI).x[1];
    put_s(&l, "fpregs: slot ");
    put_dec(&l, me);
    put_s(&l, clean ? ": started with every register zero\n" : ": STARTED WITH SOMETHING IN THEM\n");
    flush(&l);
    for (u64 i = 0; i < 64; i++) want[i] = (me << 56) ^ (i * 0x9e3779b97f4a7c15UL);
    want[64] = (me & 3) << 22;                      /* a rounding mode of its own */
    want[65] = me & 0x1f;                           /* and exception flags */
    u64 mytp = me * 0x1111111111UL, bad = 0, rounds = 0;
    for (u64 end = millis() + 3000; millis() < end; rounds++) {
        load(want, mytp);
        if (rounds % 3 == 0) sys0(SYS_YIELD);
        else if (rounds % 3 == 1) sleep_ms(10);
        else for (u64 t = micros(); micros() - t < 15000;) {}   /* a timer tick, with no call */
        store(got, &tp);
        if (tp != mytp) bad++;
        for (int i = 0; i < 66; i++) if (got[i] != want[i]) bad++;
    }
    put_s(&l, "fpregs: slot ");
    put_dec(&l, me);
    put_s(&l, bad ? ": CHANGED " : ": kept, ");
    put_dec(&l, bad ? bad : rounds);
    put_s(&l, bad ? " times\n" : " rounds\n");
    flush(&l);
    exit_task();
}
