/* cproc: a C program that starts others (test/proc.sh): fork, exec, wait, pipes, popen, system's
   way of starting things, what a child may reach, and how many there may be. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
void __leanos_log(const char *a, const char *b);      /* the system's log, for the test */
static int bad;
static void check(int ok, const char *what) { printf("%-28s %s\n", what, ok ? "ok" : "WRONG"); bad += !ok; fflush(stdout); if (!ok) __leanos_log("WRONG: ", what); }

int main(int argc, char **argv) {
    char b[200];
    int st, p[2], n = 0;
    setvbuf(stdout, 0, _IOLBF, 0);
    if (argc > 1 && !strcmp(argv[1], "child")) {        /* what exec started */
        printf("%s %s %s\n", argv[0], argc > 2 ? argv[2] : "-", getenv("WORD") ? getenv("WORD") : "-");
        return 7;
    }
    if (argc > 1 && !strcmp(argv[1], "twice")) {        /* a file it opens itself is read from its start, once */
        char t[8];
        int f = open("two.txt", O_RDONLY), k = 0;
        while (k < 9 && read(f, t, 4) > 0) k++;
        return k;
    }
    if (argc > 1 && !strcmp(argv[1], "upper")) {        /* a filter */
        int c;
        while ((c = getchar()) != EOF) putchar(c >= 'a' && c <= 'z' ? c - 32 : c);
        return 0;
    }
    int own = 5;
    char *heap = strcpy(malloc(100), "heap");
    pid_t pid = fork();
    if (!pid) {
        own = 6;
        _exit(!strcmp(heap, "heap") && strcpy(heap, "mine") && own == 6 && getpid() > 1 ? 3 : 4);
    }
    check(pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 3, "fork, wait");
    check(own == 5 && !strcmp(heap, "heap"), "its memory is its own");
    check(wait(&st) == -1 && errno == ECHILD, "no more children");

    /* a pipe, more than it holds, and its end */
    pipe(p);
    if (!(pid = fork())) {
        close(p[0]);
        for (int i = 0; i < 40000; i += 100) {
            for (int j = 0; j < 100; j++) b[j] = (char)('a' + (i + j) % 26);
            if (write(p[1], b, 100) != 100) _exit(1);
        }
        _exit(0);
    }
    close(p[1]);
    int right = 1;
    for (long k; (k = read(p[0], b, sizeof b)) > 0;) for (long i = 0; i < k; i++) right &= b[i] == 'a' + n++ % 26;
    close(p[0]);
    waitpid(pid, &st, 0);
    check(right && n == 40000 && st == 0, "a pipe, 40000 bytes");

    /* one place in a file, for both */
    int fd = open("both.txt", O_RDWR | O_CREAT | O_TRUNC, 0644);
    write(fd, "one ", 4);
    if (!(pid = fork())) { write(fd, "two ", 4); _exit(0); }
    waitpid(pid, 0, 0);
    write(fd, "three", 5);
    lseek(fd, 0, SEEK_SET);
    memset(b, 0, sizeof b);
    check(read(fd, b, 50) == 13 && !strcmp(b, "one two three"), "a file both write");
    close(fd);
    remove("both.txt");

    /* exec: arguments, environment, a descriptor passed on */
    setenv("WORD", "from-env", 1);
    pipe(p);
    if (!(pid = fork())) {
        dup2(p[1], 1);
        close(p[0]), close(p[1]);
        execlp("cproc", "cproc", "child", "an-argument", (char *)0);
        _exit(99);
    }
    close(p[1]);
    n = 0;
    for (long k; (k = read(p[0], b + n, sizeof b - 1 - (size_t)n)) > 0;) n += (int)k;
    b[n] = 0;
    close(p[0]);
    waitpid(pid, &st, 0);
    check(WEXITSTATUS(st) == 7 && !strcmp(b, "cproc an-argument from-env\n"), "exec, its arguments");
    int two = open("two.txt", O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    write(two, "12345678", 8);
    if (!(pid = fork())) { execl("/bin/cproc", "cproc", "twice", (char *)0); _exit(99); }
    waitpid(pid, &st, 0);
    close(two);
    check(WIFEXITED(st) && WEXITSTATUS(st) == 2, "exec closes files");

    /* posix_spawn, which system and popen use, unchanged from musl */
    char *no[] = {"nothere", 0}, *up[] = {"cproc", "upper", 0};
    check(posix_spawnp(&pid, "nothere", 0, 0, no, environ) == ENOENT, "no such program");
    posix_spawn_file_actions_t fa;
    int q[2];
    pipe2(p, O_CLOEXEC), pipe2(q, O_CLOEXEC);
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[0], 0);
    posix_spawn_file_actions_adddup2(&fa, q[1], 1);
    int e = posix_spawnp(&pid, "cproc", &fa, 0, up, environ);
    close(p[0]), close(q[1]);
    write(p[1], "through a filter", 16);
    close(p[1]);
    n = 0;
    for (long k; (k = read(q[0], b + n, sizeof b - 1 - (size_t)n)) > 0;) n += (int)k;
    b[n] = 0;
    close(q[0]);
    waitpid(pid, &st, 0);
    check(!e && !st && !strcmp(b, "THROUGH A FILTER"), "posix_spawn, two pipes");

    /* a fault, a signal, a writer nobody hears */
    if (!(pid = fork())) { *(volatile int *)16 = 1; _exit(0); }
    check(waitpid(pid, &st, 0) == pid && WIFSIGNALED(st), "a child's fault is its own");
    if (!(pid = fork())) for (;;) usleep(10000);
    check(waitpid(pid, &st, WNOHANG) == 0 && !kill(pid, SIGTERM) && waitpid(pid, &st, 0) == pid && WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM, "kill");
    check(kill(9999, SIGTERM) == -1 && errno == ESRCH, "kill nobody's: no");
    pipe(p);
    if (!(pid = fork())) { close(p[0]); usleep(50000); write(p[1], "x", 1); _exit(0); }
    close(p[0]), close(p[1]);
    check(waitpid(pid, &st, 0) == pid && WIFSIGNALED(st) && WTERMSIG(st) == SIGPIPE, "a pipe nobody reads");

    /* a child reaches what its parent does, and nothing else */
    if (!(pid = fork())) {
        int a = open("mine.txt", O_WRONLY | O_CREAT, 0644), c = open("/welcome.txt", O_RDONLY), no1 = errno;
        int d = open("/bin/cproc", O_WRONLY), w = (int)write(d, "x", 1), no2 = errno;
        _exit(a >= 0 && c < 0 && no1 == EACCES && w < 0 && no2 == EACCES ? 0 : 1);
    }
    waitpid(pid, &st, 0);
    check(st == 0 && !remove("mine.txt"), "no more than its parent");

    /* three at once, not four */
    pid_t k[4];
    for (int i = 0; i < 4; i++) if (!(k[i] = fork())) for (;;) usleep(10000);
    check(k[0] > 0 && k[1] > 0 && k[2] > 0 && k[3] == -1 && errno == EAGAIN, "three children, not four");
    for (int i = 0; i < 3; i++) kill(k[i], SIGKILL);
    for (n = 0; wait(0) > 0;) n++;
    check(n == 3, "all three ended");

    /* the terminal, shared */
    if (!(pid = fork())) {
        printf("a child asks: type a word: ");
        fflush(stdout);
        __leanos_log("at the terminal", "");
        _exit(fgets(b, sizeof b, stdin) && !strcmp(b, "hello\n") ? 0 : 1);
    }
    waitpid(pid, &st, 0);
    check(st == 0, "a child reads a line");
    char *line = printf("now its parent: ") && fflush(stdout) == 0 ? fgets(b, sizeof b, stdin) : 0;
    check(line && !strcmp(b, "bye\n"), "then its parent");
    __leanos_log(bad ? "NOT all well" : "all well", "");
    printf("%s\n", bad ? "NOT all well" : "all well");
    if (!fork()) for (;;) usleep(10000);                /* left behind: it ends with this program */
    return bad != 0;
}
