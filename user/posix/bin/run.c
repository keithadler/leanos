/* run [-net] PROGRAM [FILE...]: start a program on the card by itself, in a window of its own, with
   its own folder and the files named, and nothing else; -net: and the network. The process server
   does it (user/proc.h, P_RUN), for the shell and what the shell starts, which reach every file. */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define PATH_LEN 200
static struct { char path[208]; unsigned net, files; char rest[16384 - 216]; } ask;     /* struct proc_run */

/* `name` from the top of the card, without the first '/'; "." and ".." followed. */
static int from_top(const char *name, char *to, size_t room) {
    char all[1024] = "";
    if (name[0] != '/' && !getcwd(all, sizeof all)) return 0;
    if (strlen(all) + strlen(name) + 2 > sizeof all) return 0;
    strcat(strcat(all, "/"), name);
    size_t n = 0;
    for (char *w = strtok(all, "/"); w; w = strtok(0, "/")) {
        if (!strcmp(w, ".")) continue;
        if (!strcmp(w, "..")) { while (n && to[--n] != '/') {} continue; }
        size_t k = strlen(w);
        if (n + k + 2 > room) return 0;
        if (n) to[n++] = '/';
        memcpy(to + n, w, k);
        n += k;
    }
    to[n] = 0;
    return 1;
}

int main(int argc, char **argv) {
    static const char *const why[] = {"", "not a request it takes", "no free slot: close a program first", "", "", "",
                                      "no such program", "not a program leanos can run",
                                      "only the shell, and what it starts, may run programs", "a file it may not be given"};
    int i = 1;
    if (i < argc && !strcmp(argv[i], "-net")) { ask.net = 1; i++; }
    if (i >= argc) { fputs("usage: run [-net] PROGRAM [FILE...]\n", stderr); return 2; }
    const char *name = argv[i++];
    struct stat st;
    char top[PATH_LEN + 2];
    if (argc - i > 7) { fputs("run: a program can be given 7 files at most\n", stderr); return 1; }
    if (!from_top(name, ask.path, PATH_LEN)) { fprintf(stderr, "run: %s: name too long\n", name); return 1; }
    snprintf(top, sizeof top, "/%s", name);
    if (stat(name, &st) && !stat(top, &st) && !from_top(top, ask.path, PATH_LEN)) return 1;     /* not here: the top folder's */
    char *at = ask.rest;
    for (; i < argc; i++) {
        if (stat(argv[i], &st) && errno != ENOENT) { fprintf(stderr, "run: %s: %s\n", argv[i], strerror(errno)); return 1; }
        if (!from_top(argv[i], at, PATH_LEN)) { fprintf(stderr, "run: %s: name too long\n", argv[i]); return 1; }
        at += strlen(at) + 1;
        ask.files++;
    }
    long r = syscall(5000, &ask);
    if (r > 0) { printf("started %s in slot %ld\n", name, r); return 0; }
    if (r == 0) { printf("%s is already open: it is in front now\n", name); return 0; }
    /* syscall() makes -N into errno N */
    fprintf(stderr, "run: %s: %s\n", name, errno > 0 && errno < 10 && why[errno][0] ? why[errno] : "no answer");
    return 1;
}
