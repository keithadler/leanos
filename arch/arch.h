/* Machine layer shared definitions: Raspberry Pi 4 Model B (BCM2711, Cortex-A72),
   in the default "low peripheral" address map. */
#pragma once
#include <stdint.h>
#include <stddef.h>

/* Physical memory: RAM starts at 0. The kernel image sits at 0x8_0000 (where the Pi
   firmware loads kernel8.img) with its heap after it; user frames start at FRAME_BASE. */
#define FRAME_BASE 0x04000000UL
#define PAGE_SIZE 4096UL
#define MAX_TASKS 20
#define FRAMES_PER_TASK 2048
#define SPARE_FIRST 28     /* the spare run starts 28 frames into a task's frames */
#define SPARE_PAGES 228
#define NFRAMES (FRAMES_PER_TASK * MAX_TASKS)

/* Every task sees its 8192 user pages (32 MiB) at the same virtual window (the same
   numbers `userBase` and `userPages` in LeanOS/Kernel.lean), through 16 level-3 tables. */
#define USER_BASE 0x80000000UL
#define USER_PAGES 8192
#define CODE_PAGES 16
/* An open slot's second code run (`moreCode`): the image past the first run goes there. */
#define MORE_CODE_FIRST 256
#define MORE_CODE_PAGES 496

#define PERIPHERAL_BASE 0xFE000000UL
/* The PCIe bridge's outbound window, as the ARM sees it (arch/pcie.c): the VL805's registers
   start there. Kernel only, as device memory, through level-1 entry 24 (arch/kmain.c). */
#define PCIE_CPU 0x600000000UL
#define UART0 (PERIPHERAL_BASE + 0x201000) /* PL011 */
#define GICD 0xFF841000UL                    /* GIC-400 distributor */
#define GICC 0xFF842000UL                    /* GIC-400 CPU interface */
#define TIMER_IRQ 30 /* EL1 physical timer, a private peripheral interrupt */

/* The registers a trap saves: x0-x30, the user stack pointer, return address, state, the
   thread pointer (TPIDR_EL0), and the SIMD registers q0-q31 with their status and control.
   The layout matches arch/boot.S. */
struct frame {
    uint64_t x[31];
    uint64_t sp, elr, spsr;
    uint64_t tpidr;
    uint32_t fpsr, fpcr;
    uint64_t q[64];         /* at 288, which the 16-byte loads and stores need aligned */
};
_Static_assert(sizeof(struct frame) == 800, "FRAME_SIZE in arch/boot.S");
_Static_assert(offsetof(struct frame, tpidr) == 272 && offsetof(struct frame, q) == 288 &&
               offsetof(struct frame, fpsr) == 280, "the offsets in arch/boot.S");

void kputc(char c);
void kputs(const char *s);
void kputhex(uint64_t v);
void kputdec(uint64_t v);
__attribute__((noreturn)) void kpanic(const char *msg);
__attribute__((noreturn)) void poweroff(void);

__attribute__((noreturn)) void enter_user(struct frame *f, uint64_t stack_top);

struct sha256 { uint32_t h[8]; uint64_t len; uint8_t buf[64]; unsigned fill; };
void sha256_init(struct sha256 *s);
void sha256_update(struct sha256 *s, const void *data, uint64_t n);
void sha256_final(struct sha256 *s, uint32_t out[8]);

/* One property tag through the firmware's mailbox (kmain.c): 1 if it answered. */
int mbox_tag(uint32_t tag, const uint32_t *in, int nin, uint32_t *out, int nout);

void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);

#define SYSREG_READ(name) ({ uint64_t _v; __asm__ volatile("mrs %0, " #name : "=r"(_v)); _v; })
#define SYSREG_WRITE(name, v) __asm__ volatile("msr " #name ", %0" :: "r"((uint64_t)(v)))
#define ISB() __asm__ volatile("isb" ::: "memory")
#define DSB(opt) __asm__ volatile("dsb " #opt ::: "memory")

static inline void mmio_w32(uint64_t a, uint32_t v) { *(volatile uint32_t *)a = v; }
static inline uint32_t mmio_r32(uint64_t a) { return *(volatile uint32_t *)a; }
static inline void mmio_w8(uint64_t a, uint8_t v) { *(volatile uint8_t *)a = v; }

/* Time, for delays and timeouts: the system counter, at the rate CNTFRQ_EL0 says. On a Pi 4
   the firmware's boot stub sets it to 54 MHz (the crystal); QEMU sets its own. Never a
   count of loop turns: how long a turn takes differs between QEMU and the chip. */
#define TIMER_HZ_UNSET 54000000UL   /* the Pi 4's crystal, if nothing set CNTFRQ_EL0 */
static inline uint64_t timer_hz(void) {
    uint64_t f = SYSREG_READ(cntfrq_el0);
    return f ? f : TIMER_HZ_UNSET;
}
static inline uint64_t timer_now(void) {
    ISB();
    return SYSREG_READ(cntpct_el0);
}
/* The counter's value `us` microseconds from now (`us` up to a few minutes). */
static inline uint64_t deadline_us(uint64_t us) { return timer_now() + us * timer_hz() / 1000000; }
static inline int passed(uint64_t deadline) { return timer_now() >= deadline; }
static inline void delay_us(uint64_t us) {
    uint64_t d = deadline_us(us);
    while (!passed(d)) {}
}
