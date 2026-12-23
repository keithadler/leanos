/* stop SLOT: end whatever program runs in open slot SLOT (ps lists them), answering or not. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
int main(int argc, char **argv) {
    char *end = "";
    long slot = argc == 2 ? strtol(argv[1], &end, 10) : 0;
    if (slot < 10 || slot > 15 || *end) { fputs("usage: stop SLOT (10 to 15, from ps)\n", stderr); return 2; }
    if (syscall(5001, slot) == 0) { puts("stopped"); return 0; }
    fprintf(stderr, "stop: %s\n", errno == 3 ? "nothing running there" : "only the shell, and what it starts, may");
    return 1;
}
