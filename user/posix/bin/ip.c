/* ip: this computer's address on the network, and who gave it. */
#include "net.h"
int main(void) {
    struct { unsigned ip, mask, gateway, dns; unsigned char mac[6], device, up; } i = {0};     /* struct net_info */
    struct net_ask a = {.op = NET_INFO, .data = (char *)&i, .room = sizeof i};
    long e = syscall(5002, &a);
    const char *why = e ? net_error(e) : !i.device ? "no network adapter" : !i.up ? "no address yet" : 0;
    if (why) { fprintf(stderr, "ip: %s\n", why); log_line("ip", "", why); return 1; }
    char s[3][16];
    unsigned v[3] = {i.ip, i.gateway, i.dns};
    for (int k = 0; k < 3; k++)
        snprintf(s[k], sizeof s[k], "%u.%u.%u.%u", v[k] >> 24, v[k] >> 16 & 255, v[k] >> 8 & 255, v[k] & 255);
    printf("address %s\ngateway %s\nDNS     %s\nMAC     %02x:%02x:%02x:%02x:%02x:%02x\n", s[0], s[1], s[2],
           i.mac[0], i.mac[1], i.mac[2], i.mac[3], i.mac[4], i.mac[5]);
    log_line("ip", "", s[0]);
    return 0;
}
