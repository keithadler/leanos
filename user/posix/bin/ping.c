/* ping HOST: whether it answers, and how fast, four times. */
#include "net.h"
int main(int argc, char **argv) {
    if (argc != 2) { fputs("usage: ping HOST\n", stderr); return 2; }
    int answered = 0;
    for (int k = 0; k < 4; k++) {
        struct net_ask a = {.op = NET_PING, .text = argv[1]};
        long e = syscall(5002, &a);
        if (e) { fprintf(stderr, "ping: %s\n", net_error(e)); if (e != 4) break; continue; }
        answered++;
        printf("answer from %lu.%lu.%lu.%lu in %lu ms\n", a.x3 >> 24 & 255, a.x3 >> 16 & 255, a.x3 >> 8 & 255, a.x3 & 255, a.x2);
        fflush(stdout);
    }
    char what[256], how[32];
    snprintf(what, sizeof what, "%s ", argv[1]);
    snprintf(how, sizeof how, "%d of 4 answered", answered);
    log_line("ping", what, how);
    return !answered;
}
