/* For the tests: fill FILE KB C: FILE becomes KB KiB of the letter C, made beside it and put in place
   by one rename, so FILE is always its old self or the new one, whole. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
int main(int argc, char **argv) {
    static char piece[16000];
    char tmp[256], l[400];
    long kb = argc > 2 ? atol(argv[2]) : 0;
    memset(piece, argc > 3 ? argv[3][0] : 'x', sizeof piece);
    snprintf(tmp, sizeof tmp, "%s.part~", argv[1]);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644), ok = fd >= 0;
    for (long left = kb * 1024; ok && left > 0; left -= sizeof piece) {
        size_t n = left < (long)sizeof piece ? (size_t)left : sizeof piece;
        ok = write(fd, piece, n) == (ssize_t)n;
    }
    if (fd >= 0) close(fd);
    ok = ok && !rename(tmp, argv[1]);
    if (!ok && fd >= 0) unlink(tmp);
    snprintf(l, sizeof l, "fill %s -> %s", argv[1], ok ? "ok" : "failed");
    syscall(5003, l);
    return !ok;
}
