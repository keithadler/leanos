/* cnet: the C library's folders, descriptors and sockets on leanos (test/sockets.sh). Given a
   file whose one line is HOST PORT, it talks to a server there that answers a line with
   200,000 bytes, after a pause; without the network, it must be refused. */
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <netdb.h>
#include <regex.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

static int bad;
static void check(int ok, const char *what) {
    printf("%-34s%s\n", what, ok ? "ok" : "WRONG");
    if (!ok) { printf("  errno %d %s\n", errno, strerror(errno)); bad++; }
}

static void folders(void) {
    char b[300];
    struct stat st;
    int seen = 0, dots = 0, other = 0;
    mkdir("many", 0755);
    for (int i = 0; i < 300; i++) {            /* more than one LIST brings */
        snprintf(b, sizeof b, "many/f%03d", i);
        int fd = open(b, O_WRONLY | O_CREAT, 0644);
        if (fd < 0 || close(fd)) break;
    }
    DIR *d = opendir("many");
    for (struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.') dots++;
        else if (e->d_name[0] == 'f' && e->d_type == DT_REG) seen++;
        else other++;
    }
    if (d) { rewinddir(d); check(readdir(d) != 0, "rewind"); closedir(d); }
    check(seen == 300 && dots == 2 && !other, "300 files in a folder");
    check(chdir("many") == 0 && getcwd(b, sizeof b) && !strcmp(b, "/apps/cnet/many"), "chdir, getcwd");
    check(stat("f007", &st) == 0 && S_ISREG(st.st_mode) && stat("..", &st) == 0 && S_ISDIR(st.st_mode), "stat from there");
    glob_t g;
    check(glob("f01*", 0, 0, &g) == 0 && g.gl_pathc == 10 && !strcmp(g.gl_pathv[9], "f019"), "glob");
    check(rmdir("../many") == -1 && errno == ENOTEMPTY, "a full folder stays");
    for (int i = 0; i < 300; i++) { snprintf(b, sizeof b, "f%03d", i); unlink(b); }
    check(chdir("..") == 0 && rmdir("many") == 0 && !opendir("many") && errno == ENOENT, "rmdir");
    errno = 0;
    check(!opendir("/apps/lua") && errno, "another's folder: no");
    struct statvfs v;
    check(statvfs(".", &v) == 0 && v.f_bfree > 0 && v.f_bfree <= v.f_blocks, "statvfs");
    regex_t re;
    check(!regcomp(&re, "^a(b+)c$", REG_EXTENDED) && !regexec(&re, "abbbc", 0, 0, 0) && regexec(&re, "ac", 0, 0, 0), "regex");
}

static void descriptors(void) {
    char b[8] = {0};
    int fd = open("d.txt", O_RDWR | O_CREAT | O_TRUNC, 0644), two = dup(fd), nine = dup2(fd, 9);
    check(fd == 3 && two == 4 && nine == 9 && write(fd, "abc", 3) == 3 && write(two, "def", 3) == 3 &&
          lseek(nine, 0, SEEK_CUR) == 6, "dup shares the place");
    close(fd);
    check(lseek(two, 1, SEEK_SET) == 1 && read(nine, b, 3) == 3 && !strcmp(b, "bcd"), "and outlives the first");
    close(two); close(nine);
    check(read(9, b, 1) == -1 && errno == EBADF, "closed");
    /* the output to a file, and back, as a shell does it */
    int out = dup(1), to = open("d.txt", O_WRONLY | O_TRUNC);
    fflush(stdout);
    dup2(to, 1); close(to);
    printf("to the file\n"); fflush(stdout);
    dup2(out, 1); close(out);
    FILE *f = fopen("d.txt", "r");
    char line[40] = "";
    check(f && fgets(line, sizeof line, f) && !strcmp(line, "to the file\n") && isatty(1), "output to a file, and back");
    if (f) fclose(f);
    unlink("d.txt");
}

static int reach(const char *host, const char *port) {
    struct addrinfo hint = {.ai_socktype = SOCK_STREAM}, *a;
    int e = getaddrinfo(host, port, &hint, &a);
    if (e) { printf("getaddrinfo: %s\n", gai_strerror(e)); return -1; }
    int s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    e = s < 0 ? -1 : connect(s, a->ai_addr, a->ai_addrlen);
    int why = errno;
    freeaddrinfo(a);
    if (e) { if (s >= 0) close(s); errno = why; return -1; }
    return s;
}

static void network(const char *host, const char *port) {
    static char b[3000];
    int s = reach(host, port);
    if (s < 0 && errno == EACCES) { printf("no network for this program\n"); return; }
    check(s >= 0, "connect");
    if (s < 0) return;
    check(reach(host, port) == -1 && errno == EMFILE, "a second at once: no");
    fd_set in;
    struct timeval t = {0, 100000};
    FD_ZERO(&in); FD_SET(s, &in);
    check(select(s + 1, &in, 0, 0, &t) == 0, "nothing yet");
    check(recv(s, b, 1, MSG_DONTWAIT) == -1 && errno == EAGAIN, "would wait");
    check(send(s, "hello\n", 6, 0) == 6, "send");
    FD_ZERO(&in); FD_SET(s, &in);
    t = (struct timeval){5, 0};
    check(select(s + 1, &in, 0, 0, &t) == 1 && FD_ISSET(s, &in), "select");
    check(recv(s, b, 4, MSG_PEEK) == 4 && !memcmp(b, "0123", 4), "peek");
    long n, all = 0, wrong = 0;
    while ((n = read(s, b, sizeof b)) > 0) {
        for (long i = 0; i < n; i++) wrong += b[i] != '0' + (all + i) % 10;
        all += n;
    }
    check(n == 0 && all == 200000 && !wrong, "200,000 bytes, then the end");
    close(s);
    s = reach(host, port);
    check(s >= 0, "again");
    if (s >= 0) close(s);
    check(reach("nobody.invalid", "80") == -1 && errno == EHOSTUNREACH, "a name that is not there");
    check(reach(host, "1") == -1, "a port nobody answers");
}

int main(int argc, char **argv) {
    char host[64] = "", port[8] = "";
    FILE *f = argc > 1 ? fopen(argv[1], "r") : 0;
    if (f) { if (fscanf(f, "%63s %7s", host, port) != 2) host[0] = 0; fclose(f); }
    folders();
    descriptors();
    if (host[0]) network(host, port);
    printf("%d wrong\n", bad);
    return bad;
}
