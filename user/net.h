/* The network service's protocol, both sides. The USB driver serves it on endpoint 2
   (it owns the network adapter); the shell calls it, as capability 12, and so may a program
   from the card (capability 6 in an open slot), granting its 4-page buffer with every
   request, as with the file server: a host name or URL at byte 0, data from byte 256. The
   reply: x1 = status, x2 and x3 as each request says.

   A request is a call: the service does nothing for a plain send. It copies the name or URL
   (NET_TEXT_MAX bytes with the 0 that ends it) out of the buffer before it reads it, so the
   buffer may hold anything, and change at any time. A GET has NET_REQUEST_MS in all, however
   slowly the other side sends, and ends at once if the program that asked is stopped: until
   it ends the service answers nobody else.

   A connection (OPEN, SEND, RECV, CLOSE) is for a program that does its own talking, as lynx
   does for https: the service carries bytes and never sees what is in them. A program's
   connection is closed when the program is gone.

   A program from the card is answered only if the shell allowed it (`run -net`): the USB
   driver keeps, per open slot, the hash of the program allowed there (the kernel measured
   it, `bootinfo`), and refuses anything else in that slot with NET_DENIED. Setting the
   time is the shell's alone; allowing, the shell's (`run -net`) and Apps' (for web and lynx, started
   from the dock or the Apps window). */
#pragma once
#include "lib.h"

enum {
    NET_INFO = 1,     /* the data area gets a struct net_info */
    NET_PING = 2,     /* ping the host at byte 0 once: x2 = milliseconds */
    NET_GET = 3,      /* fetch the http:// URL at byte 0: x2 = the body's size, x3 = the HTTP status */
    NET_READ = 4,     /* the body of the last GET, from offset `arg`, into the data area: x2 = bytes */
    NET_ALLOW = 6,    /* Apps and the process server: allow (arg >> 8 & 1) the program now in open slot (arg & 255);
                         (arg >> 9 & 1): and to set the time */
    NET_OPEN = 8,     /* connect over TCP to host:port at byte 0: x2 = the connection. A program has
                         one: opening another closes it */
    NET_SEND = 9,     /* send (arg >> 8) bytes, at most NET_SEND_MAX, of the data area on connection
                         (arg & 255), and wait until the other side has them */
    NET_RECV = 10,    /* what came on connection (arg & 255), at most (arg >> 8) bytes of it, into
                         the data area, without waiting: x2 = bytes; x3 = 1 once the other side has closed and all of it was read, 2 if it broke */
    NET_CLOSE = 11,   /* done with connection `arg` */
    NET_WHERE = 12,   /* where the last GET was sent on to (its Location header), into the data
                         area: x2 = its length, 0 if nowhere */
    NET_TIME = 5,     /* ask the time server at byte 0 (host[:port]) and set the kernel's time of
                         day from it: x2 = Unix seconds */
};
enum { NET_OK = 0, NET_NO_DEVICE = 1, NET_NO_ADDRESS = 2, NET_NO_HOST = 3, NET_NO_ANSWER = 4,
       NET_UNSUPPORTED = 5, NET_BAD = 6, NET_NO_SERVICE = 7, NET_DENIED = 8, NET_BUSY = 9, NET_NO_CABLE = 10 };

struct net_info {
    unsigned ip, mask, gateway, dns;
    unsigned char mac[6];
    unsigned char device, up;
};

#define NET_BUF_PAGES 4
#define NET_TEXT_MAX 240
#define NET_REQUEST_MS 30000
#define NET_DATA_OFF 256
#define NET_CHUNK (NET_BUF_PAGES * 4096 - NET_DATA_OFF)
#define NET_BODY_MAX (512 * 1024)
#define NET_SEND_MAX 4096

#ifndef NET_SERVER
#define NET_ENDPOINT 12     /* Apps' capability to endpoint 2 */
#define NET_ENDPOINT_OPEN 6 /* an open slot's */

struct net_client { u64 cap, ep; char *buf; };

/* The buffer: the same 4 pages of the spare run the file server's client uses (never both at
   once: each request is over before the next). */
static inline void net_init(struct net_client *c, u64 spare_page) {
    c->cap = 0;
    c->ep = NET_ENDPOINT;
    c->buf = (char *)PAGE(spare_page + 224);
}

/* For a program from the card: the same, through its own capability to the service. */
static inline void net_init_open(struct net_client *c, u64 spare_page) {
    net_init(c, spare_page);
    c->ep = NET_ENDPOINT_OPEN;
}

static inline struct res net_call(struct net_client *c, u64 op, u64 arg, const char *text) {
    if (!c->cap) {
        struct res d = sys(SYS_DERIVE, 3, R | W, 224, NET_BUF_PAGES, 0);
        if (d.status != OK) { d.x[1] = NET_NO_SERVICE; return d; }
        c->cap = d.x[1] + 1;
    }
    int i = 0;
    for (; text && text[i] && i < 240; i++) c->buf[i] = text[i];
    c->buf[i] = 0;
    struct res r = sys(SYS_CALL, c->ep, op, arg, 0, c->cap);
    if (r.status != OK) r.x[1] = NET_NO_SERVICE;
    return r;
}

static inline const char *net_data(struct net_client *c) { return c->buf + NET_DATA_OFF; }
#endif
