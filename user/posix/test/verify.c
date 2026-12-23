/* For the tests: verify FILE: whether every byte of FILE is the same (what fill makes), in the log. */
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
int main(int argc, char **argv) {
    static char b[16000];
    char l[400], first = 0;
    long size = 0, n;
    int mixed = 0, fd = argc > 1 ? open(argv[1], O_RDONLY) : -1;
    if (fd >= 0) while ((n = read(fd, b, sizeof b)) > 0) {
        if (!size) first = b[0];
        for (long i = 0; i < n; i++) mixed |= b[i] != first;
        size += n;
    }
    if (fd < 0) snprintf(l, sizeof l, "verify %s -> no such file", argv[1]);
    else if (mixed) snprintf(l, sizeof l, "verify %s -> %ld bytes, mixed", argv[1], size);
    else snprintf(l, sizeof l, "verify %s -> %ld bytes of '%c'", argv[1], size, first ? first : '-');
    syscall(5003, l);
    return 0;
}
