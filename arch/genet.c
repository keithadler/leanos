/*
 * The machine layer's side of the Pi 4's Ethernet port, a Broadcom GENET v5. The controller
 * moves packets by DMA, at the addresses in its descriptors, which are registers of its own.
 * The Lean kernel never lets the driver write one (`eth_no_address_writes` in
 * LeanOS/Eth.lean); this file writes them, and only with `ethBuf k`, a packet buffer in the
 * USB driver's own frames (`eth_dma_own_memory`), and a length of at most 2 KiB.
 *
 * What the driver (user/genet.c) does itself, through the few registers the kernel lets it
 * write: the PHY, the link's speed, receive and transmit on, and giving receive buffers back.
 *
 * There is no public datasheet for the GENET. The registers and the order they are written
 * in follow U-Boot's drivers/net/bcmgenet.c and Linux's drivers/net/ethernet/broadcom/genet,
 * which both run on this chip:
 *   - stop: the receiver off, both DMA engines off (and waited for), the transmit FIFO flushed;
 *   - reset: the receive buffer block flushed, the MAC's software reset (in loopback, so it
 *     needs no clock from the PHY), its counters cleared, the longest frame set, two bytes
 *     put before each received frame (so the IP header is aligned);
 *   - only ring 16, the default one, in each direction. Its indexes count packets modulo
 *     65536; the chip may refuse to have them set to 0, so the rings start wherever they are.
 *
 * QEMU's raspi4b has no GENET. test/genet-sim/ runs this file against a model of one.
 */
#include "genet.h"

#define SYS_REV_CTRL 0x00
#define SYS_PORT_CTRL 0x04
#define SYS_RBUF_FLUSH 0x08
#define EXT_RGMII_OOB 0x8c
#define RBUF_CTRL 0x300
#define RBUF_TBUF_SIZE 0x3b4
#define UMAC_CMD 0x808
#define UMAC_MAC0 0x80c
#define UMAC_MAC1 0x810
#define UMAC_MAX_FRAME 0x814
#define UMAC_TX_FLUSH 0xb34
#define UMAC_MIB_CTRL 0xd80

#define CMD_TX_EN 1u
#define CMD_RX_EN 2u
#define CMD_SW_RESET (1u << 13)
#define CMD_LCL_LOOP (1u << 15)

/* Descriptors (12 bytes: length and status, address low, address high), ring 16's
   registers, and each engine's own. */
#define RDESC 0x2000u
#define TDESC 0x4000u
#define RRING 0x3000u
#define TRING 0x5000u
#define RDMA 0x3040u
#define TDMA 0x5040u
#define DESCS 256u

/* of a receive ring / of a transmit ring */
#define R_WRITE_PTR 0x00
#define R_PROD 0x08
#define R_CONS 0x0c
#define R_XON_XOFF 0x28
#define R_READ_PTR 0x2c
#define T_READ_PTR 0x00
#define T_CONS 0x08
#define T_PROD 0x0c
#define T_MBUF_DONE 0x24
#define T_FLOW 0x28
#define T_WRITE_PTR 0x2c
#define BUF_SIZE 0x10
#define START 0x14
#define START_HI 0x18
#define END 0x1c
#define END_HI 0x20
/* of an engine */
#define DMA_RING_CFG 0x00
#define DMA_CTRL 0x04
#define DMA_STATUS 0x08
#define DMA_BURST 0x0c
#define DMA_EN 1u
#define DMA_DISABLED 1u
#define RING16_EN (1u << 17)

#define BUF_BYTES 2048u
#define RX_BUFS 16u               /* `ethRx`: a receive ring of 16 descriptors, one a buffer */
#define TX_BUFS 8u                /* `ethTx`: a transmit ring of 32, sharing 8 */
#define TX_RING 32u

#define D_OWN 0x8000u
#define D_EOP 0x4000u
#define D_SOP 0x2000u
#define D_CRC 0x0040u
#define D_QTAG (0x3fu << 7)

static int present;               /* a GENET v5 answered */
static int on;                    /* reset, and its rings point at the packet buffers */

static uint32_t rdesc(uint32_t i) { return RDESC + 12 * i; }
static uint32_t tdesc(uint32_t i) { return TDESC + 12 * i; }

static int wait_disabled(uint32_t engine) {
    for (int i = 0; i < 500; i++) {
        if (genet_r32(engine + DMA_STATUS) & DMA_DISABLED) return 1;
        genet_udelay(10);
    }
    return 0;
}

void genet_stop(void) {
    if (!present) return;
    on = 0;
    genet_w32(UMAC_CMD, genet_r32(UMAC_CMD) & ~CMD_RX_EN);
    genet_udelay(100);                               /* a frame under way: 12 us at 1 Gb/s */
    genet_w32(TDMA + DMA_CTRL, genet_r32(TDMA + DMA_CTRL) & ~DMA_EN);
    genet_w32(RDMA + DMA_CTRL, genet_r32(RDMA + DMA_CTRL) & ~DMA_EN);
    int stopped = wait_disabled(TDMA);
    stopped = wait_disabled(RDMA) && stopped;
    genet_w32(UMAC_CMD, genet_r32(UMAC_CMD) & ~CMD_TX_EN);
    genet_w32(UMAC_TX_FLUSH, 1);
    genet_udelay(10);
    genet_w32(UMAC_TX_FLUSH, 0);
    if (!stopped) {
        kputs("leanos: Ethernet: its DMA did not stop; the port stays off\n");
        present = 0;
    }
}

int genet_probe(void) {
    uint32_t rev = genet_r32(SYS_REV_CTRL), major = (rev >> 24) & 15;
    present = on = 0;
    if (major != 6) {                                /* 6 is how a GENET v5 numbers itself */
        kputs("leanos: Ethernet: no GENET v5 (revision ");
        kputhex(rev);
        kputs("); the port is off\n");
        return 0;
    }
    present = 1;
    genet_stop();
    if (present) {
        kputs("leanos: Ethernet: GENET v5 (revision ");
        kputhex(rev);
        kputs("), its DMA stopped\n");
    }
    return present;
}

/* Set an index that counts packets to 0, or, if the chip keeps it, take what it is. */
static uint32_t index_now(uint32_t reg) {
    genet_w32(reg, 0);
    return genet_r32(reg) & 0xffff;
}

static void start(void) {
    genet_stop();
    if (!present) return;

    uint32_t flush = genet_r32(SYS_RBUF_FLUSH);
    genet_w32(SYS_RBUF_FLUSH, flush | 2);
    genet_udelay(10);
    genet_w32(SYS_RBUF_FLUSH, flush & ~2u);
    genet_udelay(10);
    genet_w32(SYS_RBUF_FLUSH, 0);
    genet_udelay(10);
    genet_w32(UMAC_CMD, 0);
    genet_w32(UMAC_CMD, CMD_SW_RESET | CMD_LCL_LOOP);
    genet_udelay(2);
    genet_w32(UMAC_CMD, 0);
    genet_w32(UMAC_MIB_CTRL, 7);
    genet_w32(UMAC_MIB_CTRL, 0);
    genet_w32(UMAC_MAX_FRAME, 1536);
    genet_w32(RBUF_CTRL, (genet_r32(RBUF_CTRL) & ~1u) | 2);   /* two bytes first, no status block */
    genet_w32(RBUF_TBUF_SIZE, 1);
    genet_w32(SYS_PORT_CTRL, 3);                     /* the external PHY, over RGMII */

    uint8_t mac[6];
    if (genet_mac(mac)) {
        genet_w32(UMAC_MAC0, (uint32_t)mac[0] << 24 | (uint32_t)mac[1] << 16 | (uint32_t)mac[2] << 8 | mac[3]);
        genet_w32(UMAC_MAC1, (uint32_t)mac[4] << 8 | mac[5]);
    }

    /* Every descriptor, used or not, holds a packet buffer's address. */
    for (uint32_t i = 0; i < DESCS; i++) {
        uint64_t rx = genet_buf(i % RX_BUFS), tx = genet_buf(RX_BUFS + i % TX_BUFS);
        genet_w32(rdesc(i) + 4, (uint32_t)rx);
        genet_w32(rdesc(i) + 8, (uint32_t)(rx >> 32));
        genet_w32(rdesc(i), BUF_BYTES << 16 | D_OWN);
        genet_w32(tdesc(i) + 4, (uint32_t)tx);
        genet_w32(tdesc(i) + 8, (uint32_t)(tx >> 32));
        genet_w32(tdesc(i), 0);
    }
    /* Nothing the processor wrote in a receive buffer may reach memory later, over a frame. */
    for (uint32_t i = 0; i < RX_BUFS; i++) genet_invalidate(genet_buf(i), BUF_BYTES);

    genet_w32(RDMA + DMA_BURST, 8);
    genet_w32(RRING + START, 0);
    genet_w32(RRING + START_HI, 0);
    genet_w32(RRING + END, RX_BUFS * 3 - 1);         /* in 32-bit words */
    genet_w32(RRING + END_HI, 0);
    uint32_t at = index_now(RRING + R_PROD);
    genet_w32(RRING + R_CONS, at);
    genet_w32(RRING + R_WRITE_PTR, at % RX_BUFS * 3);
    genet_w32(RRING + R_READ_PTR, at % RX_BUFS * 3);
    genet_w32(RRING + BUF_SIZE, RX_BUFS << 16 | BUF_BYTES);
    genet_w32(RRING + R_XON_XOFF, 5u << 16 | 16);
    genet_w32(RDMA + DMA_RING_CFG, 1u << 16);

    genet_w32(TDMA + DMA_BURST, 8);
    genet_w32(TRING + START, 0);
    genet_w32(TRING + START_HI, 0);
    genet_w32(TRING + END, TX_RING * 3 - 1);
    genet_w32(TRING + END_HI, 0);
    at = index_now(TRING + T_CONS);
    genet_w32(TRING + T_PROD, at);
    genet_w32(TRING + T_READ_PTR, at % TX_RING * 3);
    genet_w32(TRING + T_WRITE_PTR, at % TX_RING * 3);
    genet_w32(TRING + T_MBUF_DONE, 1);
    genet_w32(TRING + T_FLOW, 0);
    genet_w32(TRING + BUF_SIZE, TX_RING << 16 | BUF_BYTES);
    genet_w32(TDMA + DMA_RING_CFG, 1u << 16);

    genet_w32(TDMA + DMA_CTRL, RING16_EN | DMA_EN);
    genet_w32(RDMA + DMA_CTRL, RING16_EN | DMA_EN);
    on = 1;
}

int genet_request(uint64_t op, uint64_t a, uint64_t b, uint32_t *v) {
    if (op == 5) {
        start();
        return on;
    }
    if (!on) return 0;
    if (op == 1) {                                   /* read */
        *v = genet_r32((uint32_t)a);
    } else if (op == 2) {                            /* write one of `ethWriteOk`'s registers */
        genet_w32((uint32_t)a, (uint32_t)b);
    } else if (op == 3) {
        /* Send: only the buffer whose turn it is, and only once every earlier frame that used
           it has gone; otherwise the driver has lost count, and nothing is sent. */
        uint32_t prod = genet_r32(TRING + T_PROD) & 0xffff, cons = genet_r32(TRING + T_CONS) & 0xffff;
        if (((prod - cons) & 0xffff) >= TX_BUFS || prod % TX_BUFS != a || b > BUF_BYTES) return 0;
        genet_clean(genet_buf(RX_BUFS + a), b);
        genet_w32(tdesc(prod % TX_RING), (uint32_t)b << 16 | D_SOP | D_EOP | D_CRC | D_QTAG);
        genet_w32(TRING + T_PROD, (prod + 1) & 0xffff);
    } else if (op == 4) {
        genet_invalidate(genet_buf(a), BUF_BYTES);
    } else {
        kpanic("an Ethernet request the kernel should never have made");
    }
    return 1;
}
