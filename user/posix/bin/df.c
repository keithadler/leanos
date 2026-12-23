/* df: how much of the card is free. */
#include <stdio.h>
#include <sys/statvfs.h>
int main(void) {
    struct statvfs v;
    if (statvfs("/", &v)) { perror("df"); return 1; }
    printf("%lu KiB free of %lu\n", v.f_bfree * v.f_frsize / 1024, v.f_blocks * v.f_frsize / 1024);
    return 0;
}
