/* The machine layer's side of the Pi 4's Ethernet port: the BCM2711's GENET v5 controller.
   The Lean kernel decides every request (`sysEth` in LeanOS/Kernel.lean); arch/genet.c
   carries it out. Like arch/xhci.c, it touches the hardware only through the functions
   below, so test/genet-sim/ compiles the same file for the host, against a model of the
   controller, and arch/kmain.c provides them on a Pi. */
#pragma once
#include <stdint.h>

/* ---- what arch/genet.c needs ---- */
uint32_t genet_r32(uint32_t off);             /* a register, `off` bytes into the controller's */
void genet_w32(uint32_t off, uint32_t v);
/* Write every cache line of a range back to memory (DC CVAC), or drop them so the next read
   comes from memory (DC IVAC); then DSB SY. The buffers are 2 KiB, 2 KiB aligned, so no line
   holds anything else. */
void genet_clean(uint64_t pa, uint64_t len);
void genet_invalidate(uint64_t pa, uint64_t len);
void genet_udelay(uint64_t us);
uint64_t genet_buf(uint64_t k);               /* `ethBuf k`, from the Lean kernel */
int genet_mac(uint8_t mac[6]);                /* the board's address, from the firmware */
void kputs(const char *s);
void kputhex(uint64_t v);
void kputdec(uint64_t v);
__attribute__((noreturn)) void kpanic(const char *msg);

/* ---- what arch/genet.c does ---- */
/* Is it a GENET v5? If not, it stays off, and why goes to the console. Its DMA is stopped:
   the firmware may have used the port to look for a network boot. */
int genet_probe(void);
/* Stop its DMA, before the USB driver's frames are cleared and loaded. */
void genet_stop(void);
/* Carry out what `sysEth` approved (`devOp` 1 to 5, with `usbA` and `usbB`). 1 if done (for
   op 1, the register's value in *v), 0 if the controller is off or cannot take it now. */
int genet_request(uint64_t op, uint64_t a, uint64_t b, uint32_t *v);
