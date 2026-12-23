/* What ping, get, ip and ntp ask the network service (user/net.h, struct below: user/posix/leanos.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
enum { NET_INFO = 1, NET_PING = 2, NET_GET = 3, NET_READ = 4, NET_TIME = 5 };
struct net_ask { unsigned long op, arg, x2, x3; const char *text; char *data; unsigned long room; };
static const char *net_error(long code) {
    static const char *const why[] = {"", "no network adapter", "no address from the network", "no such host", "no answer",
        "only http:// here: lynx opens https:// pages", "not understood", "the network service did not answer", "not allowed",
        "busy", "the network cable is not plugged in"};
    return code > 0 && code < 11 ? why[code] : "not understood";
}
static void log_line(const char *cmd, const char *what, const char *how) {
    char l[400];
    snprintf(l, sizeof l, "%s %s-> %s", cmd, what, how);
    syscall(5003, l);
}
