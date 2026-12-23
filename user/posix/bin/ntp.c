/* ntp [HOST[:PORT]]: set the clock from a time server (pool.ntp.org). leanos does so itself once a day. */
#include <time.h>
#include "net.h"
int main(int argc, char **argv) {
    const char *host = argc > 1 ? argv[1] : "pool.ntp.org";
    char what[256], how[64];
    snprintf(what, sizeof what, "%s ", host);
    struct net_ask a = {.op = NET_TIME, .text = host};
    long e = syscall(5002, &a);
    if (e) { fprintf(stderr, "ntp: %s\n", net_error(e)); log_line("ntp", what, net_error(e)); return 1; }
    time_t t = (time_t)a.x2;
    strftime(how, sizeof how, "%Y-%m-%d %H:%M:%S UTC", gmtime(&t));
    printf("the time is %s\n", how);
    log_line("ntp", what, how);
    return 0;
}
