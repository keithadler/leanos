/* The Pi 4's own Ethernet port, part of the USB driver (user/usb.c includes this file): that
   task is also the network's, and owns whichever adapter there is. The controller is a
   Broadcom GENET v5 with a BCM54213PE PHY beside it.

   The kernel decides everything that could reach memory (`sysEth` in LeanOS/Kernel.lean): this
   code never names an address. It resets the controller (`eth` op 4: the machine layer points
   every descriptor at the packet buffers), sets up the PHY and the link through the four
   registers it may write, copies a frame into the transmit buffer whose turn it is and sends
   it (op 2), and takes received frames in turn, asking first that the processor sees what the
   controller wrote (op 3). The PHY settings follow Linux's (drivers/net/phy/bcm-phy-lib.c,
   broadcom.c) for "rgmii-rxid", which is how a Pi 4 is wired: the PHY delays the receive
   clock, the controller the transmit one. test/genet-sim/ runs it against a model. */

#define ETH_OFF (148 * 4096)          /* the packet buffers in the DMA area: `ethPage` */
#define ETH_BUF 2048
#define ETH_RX 16
#define ETH_TX 8
#define ETH_FRAME_MAX 1514

#define G_OOB 0x8c
#define G_CMD 0x808
#define G_MAC0 0x80c
#define G_MAC1 0x810
#define G_MDIO 0xe14
#define G_RDESC(i) (0x2000 + 12 * (i))
#define G_RPROD 0x3008
#define G_RCONS 0x300c
#define G_TCONS 0x5008
#define G_TPROD 0x500c

enum { ETH_READ = 0, ETH_WRITE = 1, ETH_SEND = 2, ETH_SYNC = 3, ETH_START = 4 };
enum { PHY = 1, BMCR = 0, BMSR = 1, PHYID1 = 2, PHYID2 = 3, ANAR = 4, ANLPAR = 5, GBCR = 9, GBSR = 10,
       AUXCTL = 0x18, SHADOW = 0x1c };

static u64 g_rd(u64 reg) {
    struct res r = sys(SYS_ETH, USB, ETH_READ, reg, 0, 0);
    return r.status == OK ? r.x[1] : 0;
}
static int g_wr(u64 reg, u64 v) { return sys(SYS_ETH, USB, ETH_WRITE, reg, v, 0).status == OK; }

/* One transaction on the PHY's management bus (about 25 us): the 16 bits, or -1. */
static int mdio(u64 word) {
    g_wr(G_MDIO, word);
    g_wr(G_MDIO, word | 1UL << 29);
    for (int i = 0; i < 1000; i++) {
        u64 v = g_rd(G_MDIO);
        if (!(v & 1UL << 29)) return v & 1UL << 28 ? -1 : (int)(v & 0xffff);
        if (i > 50) sys0(SYS_YIELD);
    }
    return -1;
}
static int phy_rd(int reg) { return mdio(2UL << 26 | (u64)PHY << 21 | (u64)reg << 16); }
static void phy_wr(int reg, int v) { mdio(1UL << 26 | (u64)PHY << 21 | (u64)reg << 16 | (u64)(v & 0xffff)); }

/* Bring the port up as far as it goes without a cable: 1 if there is one. */
static int eth_start(struct usb *u) {
    u->eth = u->eth_link = 0;
    if (sys(SYS_ETH, USB, ETH_START, 0, 0, 0).status != OK) return 0;
    int id1 = phy_rd(PHYID1), id2 = phy_rd(PHYID2);
    if (id1 <= 0 || id1 == 0xffff || id2 < 0) {
        put_s(&u->l, "usb: Ethernet: its PHY does not answer");
        say(u);
        return 0;
    }
    u64 m0 = g_rd(G_MAC0), m1 = g_rd(G_MAC1);
    if (!(m0 | m1) || (m0 >> 24 & 1)) {
        put_s(&u->l, "usb: Ethernet: the firmware gave it no address");
        say(u);
        return 0;
    }
    unsigned char *mac = u->net.mac;
    for (int k = 0; k < 4; k++) mac[k] = (unsigned char)(m0 >> (24 - 8 * k));
    mac[4] = (unsigned char)(m1 >> 8);
    mac[5] = (unsigned char)m1;

    phy_wr(BMCR, 0x8000);                             /* reset: at most half a second */
    for (int i = 0; i < 60; i++) {
        int c = phy_rd(BMCR);
        if (c >= 0 && !(c & 0x8000)) break;
        sleep_ms(10);
    }
    phy_wr(AUXCTL, 7 << 12 | 7);                      /* "misc control": the receive clock's delay on */
    int aux = phy_rd(AUXCTL);
    if (aux >= 0) phy_wr(AUXCTL, (aux & 0x7ff8) | 0x8000 | 0x0100 | 7);
    phy_wr(SHADOW, 3 << 10);                          /* "clock control": the transmit clock's off */
    int clk = phy_rd(SHADOW);
    if (clk >= 0) phy_wr(SHADOW, 0x8000 | 3 << 10 | (clk & 0x3ff & ~0x200));
    phy_wr(ANAR, 0x01e1);                             /* 10 and 100 Mb/s, half and full duplex */
    phy_wr(GBCR, 0x0200);                             /* 1000 Mb/s, full duplex */
    phy_wr(BMCR, 0x1200);                             /* agree the speed with the other end, afresh */

    u->eth = 1;
    u->eth_cons = (unsigned)g_rd(G_RCONS) & 0xffff;
    u->eth_looked = 0;
    put_s(&u->l, "usb: Ethernet port, ");
    for (int k = 0; k < 6; k++) { if (k) put_s(&u->l, ":"); put_hex2(&u->l, mac[k]); }
    say(u);
    return 1;
}

/* Look at the cable, twice a second at most: the link's speed goes to the controller when it
   comes up, and the controller stops when it goes. 1 if it changed. */
static int eth_look(struct usb *u) {
    if (!u->eth) return 0;
    u64 now = millis();
    if (u->eth_looked && now - u->eth_looked < 500) return 0;
    u->eth_looked = now ? now : 1;
    phy_rd(BMSR);                                     /* "link" stays low until read once */
    int st = phy_rd(BMSR);
    int link = st > 0 && (st & 0x24) == 0x24;         /* up, and the two ends agreed */
    if (link == u->eth_link) return 0;
    u->eth_link = link;
    if (!link) {
        g_wr(G_CMD, g_rd(G_CMD) & ~3UL);
        put_s(&u->l, "usb: Ethernet: the cable is out");
        say(u);
        return 1;
    }
    int lpa = phy_rd(ANLPAR), gb = phy_rd(GBSR), both = lpa < 0 ? 0 : lpa & 0x01e1;
    int speed = 0, half = 0;                          /* 0: 10, 1: 100, 2: 1000 Mb/s */
    if (gb > 0 && gb & 0x0800) speed = 2;
    else if (both & 0x0180) { speed = 1; half = !(both & 0x0100); }
    else half = !(both & 0x0040);
    g_wr(G_OOB, (g_rd(G_OOB) & ~(1UL << 5 | 1UL << 16)) | 1UL << 4 | 1UL << 6);
    g_wr(G_CMD, (u64)speed << 2 | (u64)half << 10 | 3);
    put_s(&u->l, speed == 2 ? "usb: Ethernet: connected at 1000 Mb/s" : speed ? "usb: Ethernet: connected at 100 Mb/s"
                                                                            : "usb: Ethernet: connected at 10 Mb/s");
    put_s(&u->l, half ? ", half duplex" : ", full duplex");
    say(u);
    return 1;
}

/* A frame that arrived, handled, and its buffer given back; 1 if there was one. */
static int eth_poll(struct usb *u) {
    unsigned prod = (unsigned)g_rd(G_RPROD) & 0xffff;
    if (prod == u->eth_cons) return 0;
    unsigned i = u->eth_cons % ETH_RX;
    u64 st = g_rd(G_RDESC(i));
    unsigned len = (unsigned)(st >> 16) & 0xfff;
    /* whole, in one buffer (start and end both set), and none of the five error bits; two
       bytes come before it */
    if ((st & 0x6000) == 0x6000 && !(st & 0x1f) && len > 2 + 14 && len <= ETH_BUF &&
        sys(SYS_ETH, USB, ETH_SYNC, i, 0, 0).status == OK)
        net_input(&u->net, u->dma + ETH_OFF + ETH_BUF * i + 2, len - 2);
    u->eth_cons = (u->eth_cons + 1) & 0xffff;
    g_wr(G_RCONS, u->eth_cons);
    return 1;
}

static int eth_out(struct usb *u, const unsigned char *frame, unsigned len) {
    if (!u->eth_link || len > ETH_FRAME_MAX) return 0;
    unsigned prod = (unsigned)g_rd(G_TPROD) & 0xffff;
    for (int i = 0; ((prod - (unsigned)g_rd(G_TCONS)) & 0xffff) >= ETH_TX; i++) {
        if (i > 200) return 0;                        /* nothing leaves: the link just went */
        sys0(SYS_YIELD);
    }
    unsigned slot = prod % ETH_TX;
    mcopy(u->dma + ETH_OFF + ETH_BUF * (ETH_RX + slot), frame, len);
    return sys(SYS_ETH, USB, ETH_SEND, slot, len, 0).status == OK;
}
