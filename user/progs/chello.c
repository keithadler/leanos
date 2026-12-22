/* chello: ordinary C, with nothing of leanos's in it (test/posix.sh runs it). It checks the
   library the way a program would use it, and prints "ok" or what went wrong. */
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int bad, counter = 41;                    /* a writable global, with a first value */
static char zeros[1000];
static void check(int ok, const char *what) { printf("%-28s %s\n", what, ok ? "ok" : "WRONG"); bad += !ok; }
static int by_number(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static void goodbye(void) { printf("atexit ran\n"); }

int main(int argc, char **argv) {
    char b[200];
    printf("Hello from C: %s, %d argument%s\n", argv[0], argc - 1, argc == 2 ? "" : "s");
    snprintf(b, sizeof b, "%.3f %g %e %05d %x %s %c%%", 3.14159265, 0.1, 12345.678, -42, 0xbeef, "str", 'z');
    check(!strcmp(b, "3.142 0.1 1.234568e+04 -0042 beef str z%"), "printf");
    check(fabs(sqrt(2) - 1.41421356237309515) < 1e-15 && floor(-2.5) == -3 && fmod(7.5, 2) == 1.5, "math");
    check(strtod("6.02214076e23", 0) == 6.02214076e23 && strtol("-0x1f", 0, 16) == -31, "strtod, strtol");
    int same = zeros[0] == 0 && zeros[999] == 0;
    check(++counter == 42 && same, "globals");
    int v[200];
    for (int i = 0; i < 200; i++) v[i] = i * 7919 % 211;
    qsort(v, 200, sizeof *v, by_number);
    int sorted = 1;
    for (int i = 1; i < 200; i++) sorted &= v[i - 1] <= v[i];
    check(sorted, "qsort");
    /* the heap: many sizes, freed out of order, over and over: it must be given back */
    void *p[50] = {0};
    int fits = 1;
    for (int i = 0; i < 5000; i++) {
        int k = i * 31 % 50;
        free(p[k]);
        size_t n = (size_t)(i * 97 % 2000 + 1);
        if (!(p[k] = malloc(n))) { fits = 0; break; }
        memset(p[k], i, n);
    }
    for (int k = 0; k < 50; k++) free(p[k]);
    check(fits, "malloc, free");
    check(!malloc(64 << 20) && errno == ENOMEM, "malloc says no");
    /* files, in its own folder */
    FILE *f = fopen("test.txt", "w");
    int fine = f != 0;
    for (int i = 0; f && i < 3000; i++) fine &= fprintf(f, "line %d\n", i) > 0;
    fine &= f && fclose(f) == 0;
    f = fopen("test.txt", "r");
    int lines = 0, at;
    while (f && fgets(b, sizeof b, f)) fine &= sscanf(b, "line %d", &at) == 1 && at == lines++;
    if (f) fclose(f);
    check(fine && lines == 3000, "write, read a file");
    f = fopen("test.txt", "r+");
    fine = f && fseek(f, -10, SEEK_END) == 0 && fgets(b, 11, f) && strcmp(b, "\n") && ftruncate(fileno(f), 20000) == 0;
    fine &= f && fseek(f, 0, SEEK_END) == 0 && ftell(f) == 20000;
    if (f) fclose(f);
    f = fopen("test.txt", "r");
    fine &= f && fgets(b, sizeof b, f) && !strcmp(b, "line 0\n");
    if (f) fclose(f);
    check(fine, "seek, truncate");
    check(remove("test.txt") == 0 && !fopen("test.txt", "r") && errno == ENOENT, "remove");
    /* what it was not given */
    check(!fopen("/welcome.txt", "r") && errno == EACCES, "another's file: no");
    check(!fopen("/new.txt", "w") && errno == EACCES, "a file at the top: no");
    if (argc > 1) {
        f = fopen(argv[1], "r");
        check(f && fgets(b, sizeof b, f), "the file it was given");
        if (f) fclose(f);
    }
    time_t t = time(0);
    check(t >= 0 && gmtime(&t), "time");
    atexit(goodbye);
    printf("What is your name? ");
    fflush(stdout);
    if (fgets(b, sizeof b, stdin)) { b[strcspn(b, "\n")] = 0; printf("Hi, %s: %d wrong\n", b, bad); }
    return bad;
}
