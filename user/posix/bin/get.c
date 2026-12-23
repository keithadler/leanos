/* get URL [FILE]: fetch an http:// page into FILE (else the URL's last name, or index.html). */
#include "net.h"
int main(int argc, char **argv) {
    if (argc < 2 || argc > 3) { fputs("usage: get URL [FILE]\n", stderr); return 2; }
    static char data[16384 - 256];
    char name[56] = "index.html", what[256], how[64];
    const char *last = strrchr(argv[1], '/');
    size_t n = last ? strcspn(last + 1, "?") : 0;
    if (argc == 3) snprintf(name, sizeof name, "%s", argv[2]);
    else if (n) snprintf(name, sizeof name, "%.*s", (int)(n < 55 ? n : 55), last + 1);
    const char *to = argc == 3 ? argv[2] : name;
    snprintf(what, sizeof what, "%s ", argv[1]);
    struct net_ask a = {.op = NET_GET, .text = argv[1]};
    long e = syscall(5002, &a);
    if (e) { fprintf(stderr, "get: %s\n", net_error(e)); log_line("get", what, net_error(e)); return 1; }
    unsigned long size = a.x2, http = a.x3;
    FILE *f = fopen(to, "w");
    int ok = f != 0;
    for (unsigned long off = 0; ok && off < size;) {
        struct net_ask r = {.op = NET_READ, .arg = off, .data = data, .room = sizeof data};
        ok = !syscall(5002, &r) && r.x2 && fwrite(data, 1, r.x2, f) == r.x2;
        off += r.x2;
    }
    if (f && fclose(f)) ok = 0;
    printf("%s %lu bytes as %s (HTTP %lu)\n", ok ? "saved" : "could not save", size, to, http);
    snprintf(how, sizeof how, "%lu bytes, HTTP %lu%s", size, http, ok ? "" : ", not saved");
    log_line("get", what, how);
    return !ok;
}
