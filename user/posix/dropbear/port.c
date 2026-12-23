/* What Dropbear (third_party/dropbear) takes from a C library and a compiler's, and leanos's have not. */
#include <fcntl.h>
#include <shadow.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

/* There is no file of passwords. */
struct spwd *getspnam(const char *name) { (void)name; return 0; }

/* Ask at the keyboard, wherever input comes from, and do not show what is typed. */
char *getpass(const char *prompt) {
    static char line[256];
    struct termios was, quiet;
    int fd = open("/dev/tty", O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    tcgetattr(fd, &was);
    quiet = was;
    quiet.c_lflag &= ~(tcflag_t)(ECHO | ISIG);
    quiet.c_lflag |= ICANON;
    quiet.c_iflag |= ICRNL;
    tcsetattr(fd, TCSAFLUSH, &quiet);
    write(fd, prompt, strlen(prompt));
    ssize_t n = read(fd, line, sizeof line);
    if (n > 0 && (line[n - 1] == '\n' || n == sizeof line)) n--;
    tcsetattr(fd, TCSAFLUSH, &was);
    write(fd, "\n", 1);
    close(fd);
    if (n < 0) return 0;
    line[n] = 0;
    return line;
}

/* 128 bits by 128, as libtommath divides two digits by one; in halves, since a compiler makes
   a shift of 128 bits a call too. */
unsigned __int128 __udivti3(unsigned __int128 a, unsigned __int128 b) {
    unsigned long ah = (unsigned long)(a >> 64), al = (unsigned long)a, qh = 0, ql = 0, rh = 0, rl = 0;
    unsigned long bh = (unsigned long)(b >> 64), bl = (unsigned long)b;
    if (!ah && !bh) return al / bl;
    for (int i = 0; i < 128; i++) {
        unsigned long carry = rh >> 63;
        rh = rh << 1 | rl >> 63;
        rl = rl << 1 | ah >> 63;
        ah = ah << 1 | al >> 63;
        al <<= 1;
        qh = qh << 1 | ql >> 63;
        ql <<= 1;
        if (carry || rh > bh || (rh == bh && rl >= bl)) {
            rh -= bh + (rl < bl);
            rl -= bl;
            ql |= 1;
        }
    }
    return (unsigned __int128)qh << 64 | ql;
}
