/* What a C program written for Unix finds under musl on leanos: this file answers the system
   calls musl would make to Linux, with a program's own memory, its window, and the files it
   was given. It is part of the program, in its memory, with its capabilities: it grants
   nothing, and what it gets wrong it gets wrong for that program alone.

   Memory: code and constants in the code run; the stack, the window's pixels,
   .data (copied there from the code run at the start), .bss and the heap (brk) in the
   large run, the heap going on into the spare run, after the fonts; the file server's
   buffer in the spare run's last pages.

   Input and output 0, 1 and 2 are a terminal, drawn in the program's window: the escape
   sequences of a VT100 that editors and shells use, in 16 colors. The window opens with the
   first output or input. Names of files: "/x" is x at the top of the card; "x" is in the
   program's own folder, apps/NAME. argv is the program's name, then the files it was given
   (run NAME FILE...), each from the top. Which files it may touch is the file server's to
   say, not this file's.

   A program started with `run -net` may connect sockets, one at a time (TCP, no listening).
   Processes: fork, exec, wait, kill and pipes, by asking the process server (user/proc.h). The
   first program of a family has the window; the others' terminal is two pipes to it, which it
   serves while it waits (pump). There are no threads and no signal handlers: a signal ends a
   process or does nothing. What is missing answers ENOSYS. */
#define memset leanos_memset            /* lib.h's own copies, beside musl's */
#define memcpy leanos_memcpy
#include "../app.h"
#include "../fs.h"
#include "../net.h"
#include "../proc.h"
#include "../zone.h"
#undef memset
#undef memcpy
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <fcntl.h>
#include <dirent.h>
#include <elf.h>
#include <limits.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <termios.h>
#include <unistd.h>
#include <time.h>
#include "kstat.h"

#include "screen.h"
#define CW 7
#define CH 16
#define PADX 6
#define PADY 5
#define WW (COLS * CW + 2 * PADX)
#define WH (ROWS * CH + 2 * PADY)
#define WIN_PAGES ((WW * WH * 4 + 4095) / 4096)
/* The large run (capability 8), 4 MiB at page 2048: 256 KiB of stack, with the page below it
   not mapped, so running out of it stops the program; then the window, .data, .bss, and the
   heap to the end. The heap goes on into the spare run, mapped again at page 3072: from after the fonts
   (tools/mkassets.py; the Makefile checks they fit) to the file server's buffer. */
#define LARGE 8
#define WIN_AT 64
extern char __data_start[], __bss_start[], __bss_end[];         /* user/posix/posix.ld */
_Static_assert(PAGE(2048 + WIN_AT + WIN_PAGES) == 0x8091d000, "where posix.ld puts .data");
#define HEAP ((u64)__bss_end)
#define FONT_PAGES 40
#define MORE_HEAP 3072
#define HEAP_END PAGE(MORE_HEAP + FS_BUF_OFFSET - FONT_PAGES)
#define LARGE_END PAGE(MORE_HEAP)
#define FIRST_IMAGE (16 * 4096UL)               /* the first code run, in a program's image */
#define NSTRINGS 256                            /* arguments and environment, for exec */
#define NFILES 16                               /* files open at once, the terminal one of them */
#define NFDS 32                                 /* descriptors: dup gives one file several */
#define NSIGNALS 31
#define NHOSTS 8                                /* names getaddrinfo has been asked for */
#define NETIN 2048                              /* what came on the connection and was not read */
#define NARGS 9
#define NOPTS 12                                /* __leanos_options, at most */
#define LINE_MAX_ 1024                          /* a line being typed */
#define NHIST 24                                /* lines the up arrow brings back */
#define HIST_LINE 256
#define INPUT 4600                              /* a whole paste, and some keys */

extern struct scrollback __leanos_history __attribute__((weak));
#define HISTORY (&__leanos_history)
enum { T_FREE, T_TTY, T_FILE, T_DIR, T_SOCK, T_PIPE, T_NULL, T_LOG };
struct file { int type, refs, flags; u64 off; char path[FS_PATH_MAX + 1]; int obj; };   /* a socket's path: host:port */

static struct {
    struct fs_client fs;
    struct surface win;
    struct font mono;
    u64 brk0, brk;
    struct file f[NFILES];                      /* f[0] is the terminal */
    unsigned char fd[NFDS];                     /* a descriptor's file, + 1 (0: closed) */
    char own[FS_PATH_MAX + 1];                  /* the program's folder */
    char cwd[FS_PATH_MAX + 1];                  /* the folder it is in: at first its own */
    /* the network: one connection, all the service gives a program */
    struct net_client net;
    int conn, conn_end;                         /* + 1 (0: none); 1 closed by the other side, 2 broken */
    char netin[NETIN];
    int nethead, netlen;
    char host[NHOSTS][NET_TEXT_MAX - 8];
    int nhost;
    /* the terminal */
    int open, dirty, raw_used, printed;
    struct cell cell[ROWS][COLS];
    unsigned touched;                           /* rows to draw, a bit each */
    int x, y, sx, sy, wrap, hide, drawn_y;
    unsigned char fg, bg, bold, inverse;
    int esc, np, p[8], priv;                    /* a sequence being read */
    int top, bot;                               /* the rows that scroll: from top up to bot */
    int appkeys, lines, last;                   /* arrows as ESC O; line drawing; the last character, for REP */
    unsigned rune;                              /* a character of several bytes being read, */
    int more;                                   /* and how many bytes of it are to come */
    struct { int on, x, y; struct cell cell[ROWS][COLS]; } alt;     /* the screen a full-screen program covered */
    struct termios tio;
    char tz[24];                                /* TZ=..., in the environment */
    u64 tz_at;
    unsigned char in[INPUT];
    int ihead, ilen, eof;
    /* processes (user/proc.h) */
    long pid;
    int child;                                  /* the terminal is the pipes below, not the window */
    int out, keys, modes;                       /* + 1 (0: none yet): what children print, what they
                                                   read, and the terminal's modes, a shared number */
    int front;                                  /* + 1: the shared number of the group in front, */
    u64 front_group;                            /* which Ctrl-C stops and which may read the terminal */
    int children, ended;                        /* not waited for; and of those, how many SIGCHLD has told of */
    /* signals: raised here, by the program itself, its terminal or a child's end, and delivered as
       a system call returns */
    struct action { void (*fn)(int); u64 flags; void *restorer; u64 mask; } act[NSIGNALS + 1];
    u64 pending, mask;                          /* a bit each */
    u64 polled;                                 /* when a program that only prints last looked at its keys */
    unsigned closing;                           /* descriptors exec closes, a bit each */
} S;

static void say(const char *a, const char *b) {
    struct line l = {.n = 0};
    put_s(&l, S.own[0] ? S.own + 5 : "program");
    put_s(&l, ": ");
    put_s(&l, a);
    put_s(&l, b);
    put_s(&l, "\n");
    flush(&l);
}
/* For a port that has something to say in the log. */
void __leanos_log(const char *a, const char *b) { say(a, b); }

/* ---- the process server ---- */

static void moved(struct file *f);
extern const int __leanos_shell;
/* Ask it; `lend`: with the 4-page buffer, whose first byte is S.fs.buf. */
static struct res ask(u64 op, u64 a, u64 b, int lend) {
    struct res r = sys(SYS_CALL, PROC_ENDPOINT, op, a, b, lend ? S.fs.cap : 0);
    if (r.status != OK) r.x[1] = P_BAD;
    return r;
}
static u64 shared(int obj) { return ask(P_GET, (u64)obj - 1, 0, 0).x[2]; }
static void share(int obj, u64 v) { ask(P_SET, (u64)obj - 1, v, 0); }

/* Some of b into pipe `obj`, or some of it into b: as read() and write() answer. With `wait`, not
   -EAGAIN. */
static void ready(int obj, u64 end) { ask(P_READY, (u64)obj - 1, end, 0); }
static long pipe_write(int obj, const void *b, u64 n, int wait) {
    if (n > PROC_CHUNK) n = PROC_CHUNK;
    memcpy(S.fs.buf, b, n);
    struct res r;
    while ((r = ask(P_WRITE, (u64)obj - 1, n, 1)).x[1] == P_AGAIN && wait) ready(obj, 2);
    return r.x[1] == P_OK ? (long)r.x[2] : r.x[1] == P_AGAIN ? -EAGAIN : r.x[1] == P_BROKEN ? -EPIPE : -EBADF;
}
static long pipe_read(int obj, void *b, u64 n, int wait) {
    struct res r;
    while ((r = ask(P_READ, (u64)obj - 1, n > PROC_CHUNK ? PROC_CHUNK : n, 1)).x[1] == P_AGAIN && wait) ready(obj, 1);
    if (r.x[1] != P_OK) return r.x[1] == P_AGAIN ? -EAGAIN : -EBADF;
    memcpy(b, S.fs.buf, r.x[2]);
    return (long)r.x[2];
}

/* ---- signals ---- */

#define BIT(sig) (1UL << ((sig) - 1))
static int catches(int sig) { return S.act[sig].fn != SIG_DFL && S.act[sig].fn != SIG_IGN; }
static int ends_it(long sig) { return sig != SIGCHLD && sig != SIGCONT && sig != SIGURG && sig != SIGWINCH && !(sig >= SIGSTOP && sig <= SIGTTOU); }
static void raise_here(int sig) { if (sig > 0 && sig <= NSIGNALS) S.pending |= BIT(sig); }
/* Whether a signal is waiting that the program would hear: what a wait stops for. */
static int heard(void) {
    for (int s = 1; s <= NSIGNALS; s++)
        if ((S.pending & ~S.mask) >> (s - 1) & 1 && (catches(s) || (S.act[s].fn == SIG_DFL && ends_it(s)))) return 1;
    return 0;
}
/* SIGCHLD, for children that ended since it was last looked at. */
static void notice_children(void) {
    if (!S.children || !catches(SIGCHLD)) return;
    int n = (int)ask(P_WAIT, 0, 2, 0).x[3];
    if (n > S.ended) raise_here(SIGCHLD);
    S.ended = n;
}
static u64 ignored(void) {
    u64 v = 0;
    for (int s = 1; s <= NSIGNALS; s++) if (S.act[s].fn == SIG_IGN) v |= BIT(s);
    return v;
}
__attribute__((noreturn)) static void end_process(int status);
/* Runs the handlers. Whether a call one of them interrupted is to go on. A handler may leave by
   longjmp: nothing here is in the middle of anything. */
static int deliver(void) {
    int go_on = 1;
    for (u64 due; (due = S.pending & ~S.mask);) {
        int s = __builtin_ctzl(due) + 1;
        S.pending &= ~BIT(s);
        struct action a = S.act[s];
        if (a.fn == SIG_IGN || (a.fn == SIG_DFL && !ends_it(s))) continue;
        if (a.fn == SIG_DFL) { if (S.child) end_process(s); exit_task(); }
        if (!(a.flags & SA_RESTART)) go_on = 0;
        if (a.flags & SA_RESETHAND) S.act[s].fn = SIG_DFL;
        u64 before = S.mask;
        S.mask |= a.mask | (a.flags & SA_NODEFER ? 0 : BIT(s));
        if (a.flags & SA_SIGINFO) {
            siginfo_t info = {.si_signo = s};
            ucontext_t context;
            memset(&context, 0, sizeof context);
            ((void (*)(int, siginfo_t *, void *))(void *)a.fn)(s, &info, &context);
        } else a.fn(s);
        S.mask = before;
    }
    return go_on;
}

/* The terminal's modes as one number, for a family to share: what programs here change. */
static const struct { int field; unsigned bit; } MODES[] = {
    {0, ICRNL}, {0, IXON}, {1, OPOST}, {1, ONLCR}, {3, ICANON}, {3, ECHO}, {3, ISIG}, {3, IEXTEN}};
static u64 modes_of(const struct termios *t) {
    const tcflag_t f[4] = {t->c_iflag, t->c_oflag, t->c_cflag, t->c_lflag};
    u64 v = (u64)t->c_cc[VMIN] << 8 | (u64)t->c_cc[VTIME] << 16;
    for (unsigned i = 0; i < sizeof MODES / sizeof *MODES; i++) v |= (u64)!!(f[MODES[i].field] & MODES[i].bit) << i;
    return v;
}
static void set_modes(struct termios *t, u64 v) {
    tcflag_t *f[4] = {&t->c_iflag, &t->c_oflag, &t->c_cflag, &t->c_lflag};
    for (unsigned i = 0; i < sizeof MODES / sizeof *MODES; i++)
        *f[MODES[i].field] = v >> i & 1 ? *f[MODES[i].field] | MODES[i].bit : *f[MODES[i].field] & ~MODES[i].bit;
    t->c_cc[VMIN] = v >> 8 & 255;
    t->c_cc[VTIME] = v >> 16 & 255;
}
static u64 front_group(void) { return S.front ? shared(S.front) : S.front_group; }
static struct termios *modes(void) {
    if (S.modes) set_modes(&S.tio, shared(S.modes));
    return &S.tio;
}

/* ---- the terminal's screen ---- */

static unsigned color(unsigned c) {
    static const unsigned table[16] = {
        0x1b1d2a, 0xf0717b, 0x86d17a, 0xe6c46a, 0x7aa7f7, 0xc792ea, 0x6fd0e0, 0xd6d9e6,
        0x6b7089, 0xff8b92, 0xa5e89a, 0xffdc8a, 0x9cc0ff, 0xdcb0ff, 0x93e6f2, 0xffffff};
    return table[c & 15];
}

static void draw_row(int y) {
    struct surface *s = &S.win;
    int top = PADY + y * CH;
    int back = HISTORY ? HISTORY->offset : 0;
    struct cell *row = y < back ? HISTORY->row[(HISTORY->next + BACK_ROWS + y - back) % BACK_ROWS]
                                : S.cell[y - back];
    for (int x = 0; x < COLS; x++) {
        struct cell *c = &row[x];
        unsigned fg = color(c->fg + (c->bold && c->fg < 8 ? 8 : 0)), bg = color(c->bg);
        if (!back && x == S.x && y == S.y && !S.hide) { unsigned t = fg; fg = bg; bg = t; }
        fill(s, PADX + x * CW, top, CW, CH, bg);
        if (c->c > 32) {
            char one[2] = {(char)c->c, 0};
            font_text(s, &S.mono, PADX + x * CW, top + 12, one, fg);
        }
    }
}

static void draw(void) {
    if (S.drawn_y != S.y) S.touched |= 1u << S.drawn_y;
    S.touched |= 1u << S.y;
    S.drawn_y = S.y;
    for (int y = 0; y < ROWS; y++) if (S.touched >> y & 1) draw_row(y);
    S.touched = 0;
    S.dirty = 1;
}

static void blank(int y, int x0, int x1) {
    for (int x = x0; x < x1; x++) S.cell[y][x] = (struct cell){' ', S.fg, S.bg, 0};
    S.touched |= 1u << y;
}

/* Rows y0 up to y1 move up by n (down, if n is below 0); blank ones come in behind them. */
static void shift(int y0, int y1, int n) {
    int h = y1 - y0, k = n < 0 ? -n : n;
    if (k > h) k = h;
    if (HISTORY && !S.alt.on && !y0 && y1 == ROWS && n > 0) {
        for (int i = 0; i < k; i++) {
            memcpy(HISTORY->row[HISTORY->next], S.cell[i], sizeof S.cell[i]);
            HISTORY->next = (HISTORY->next + 1) % BACK_ROWS;
            if (HISTORY->count < BACK_ROWS) HISTORY->count++;
        }
    }
    for (int i = 0; i < h; i++) {
        int y = n < 0 ? y1 - 1 - i : y0 + i;
        if (i < h - k) { memcpy(S.cell[y], S.cell[n < 0 ? y - k : y + k], sizeof S.cell[y]); S.touched |= 1u << y; }
        else blank(y, 0, COLS);
    }
}

static void scroll_all(void) { S.top = 0; S.bot = ROWS; }
static void newline(void) { if (S.y == S.bot - 1) shift(S.top, S.bot, 1); else if (S.y < ROWS - 1) S.y++; }
static void upline(void) { if (S.y == S.top) shift(S.top, S.bot, -1); else if (S.y) S.y--; }

/* The other screen, for a program that fills the window and puts back what was there. */
static void other_screen(int on) {
    if (on == S.alt.on) return;
    S.alt.on = on;
    if (on) {
        memcpy(S.alt.cell, S.cell, sizeof S.cell);
        S.alt.x = S.x;
        S.alt.y = S.y;
        for (int y = 0; y < ROWS; y++) blank(y, 0, COLS);
    } else {
        memcpy(S.cell, S.alt.cell, sizeof S.cell);
        S.x = S.alt.x;
        S.y = S.alt.y;
        S.touched = (1u << ROWS) - 1;
        scroll_all();
    }
}

static void open_window(void) {
    if (S.open) return;
    S.open = 1;
    S.win = surface_of((unsigned *)PAGE(2048 + WIN_AT), WW, WH);
    fill(&S.win, 0, 0, WW, WH, color(0));
    S.fg = 7;
    scroll_all();
    for (int y = 0; y < ROWS; y++) blank(y, 0, COLS);
    draw();
    char title[9] = {0};
    for (int i = 0; i < 8 && S.own[0] && S.own[5 + i]; i++) title[i] = S.own[5 + i];
    if (title[0] >= 'a' && title[0] <= 'z') title[0] -= 32;
    u64 id, r = app_open_cap(LARGE, WIN_AT, WW, WH, 0, title[0] ? title : "Program", &id);
    say("opened a window", outcome(r));
    if (r != OK) exit_task();
}

static void put_in(const char *s) { while (*s && S.ilen < INPUT) S.in[(S.ihead + S.ilen++) % INPUT] = (unsigned char)*s++; }

static void sgr(int n) {
    if (n == 0) S.fg = 7, S.bg = 0, S.bold = S.inverse = 0;
    else if (n == 1) S.bold = 1;
    else if (n == 7) S.inverse = 1;
    else if (n == 22) S.bold = 0;
    else if (n == 27) S.inverse = 0;
    else if (n >= 30 && n < 38) S.fg = (unsigned char)(n - 30);
    else if (n == 39) S.fg = 7;
    else if (n >= 40 && n < 48) S.bg = (unsigned char)(n - 40);
    else if (n == 49) S.bg = 0;
    else if (n >= 90 && n < 98) S.fg = (unsigned char)(n - 82);
    else if (n >= 100 && n < 108) S.bg = (unsigned char)(n - 92);
}

/* One of 256 colors, or a red, green and blue, as the nearest of the 16 there are. */
static unsigned char near_color(int r, int g, int b) {
    int best = 0, far = 1 << 30;
    for (unsigned i = 0; i < 16; i++) {
        unsigned c = color(i);
        int dr = r - (int)(c >> 16), dg = g - (int)(c >> 8 & 255), db = b - (int)(c & 255), d = dr * dr + dg * dg + db * db;
        if (d < far) far = d, best = (int)i;
    }
    return (unsigned char)best;
}
static unsigned char of_256(int n) {
    static const unsigned char step[6] = {0, 95, 135, 175, 215, 255};
    if (n < 16) return (unsigned char)(n < 0 ? 0 : n);
    if (n > 231) { int v = 8 + 10 * (n - 232); return near_color(v, v, v); }
    n -= 16;
    return near_color(step[n / 36 % 6], step[n / 6 % 6], step[n % 6]);
}

/* What `m` was given: 38 and 48 take the numbers after them. */
static void sgr_all(void) {
    for (int i = 0; i < (S.np ? S.np : 1); i++) {
        int n = S.p[i];
        if ((n == 38 || n == 48) && i + 2 < S.np && S.p[i + 1] == 5) {
            *(n == 38 ? &S.fg : &S.bg) = of_256(S.p[i + 2]);
            i += 2;
        } else if ((n == 38 || n == 48) && i + 4 < S.np && S.p[i + 1] == 2) {
            *(n == 38 ? &S.fg : &S.bg) = near_color(S.p[i + 2], S.p[i + 3], S.p[i + 4]);
            i += 4;
        } else sgr(n);
    }
}

static int clamp(int v, int max) { return v < 0 ? 0 : v > max ? max : v; }

/* One character where the cursor is. */
static void show(int c) {
    if (S.wrap) { S.x = 0; newline(); S.wrap = 0; }
    S.last = c;
    S.cell[S.y][S.x] = S.inverse ? (struct cell){(unsigned char)c, S.bg, S.fg, 0} : (struct cell){(unsigned char)c, S.fg, S.bg, S.bold};
    S.touched |= 1u << S.y;
    if (S.x == COLS - 1) S.wrap = 1;
    else S.x++;
}

/* The font has the letters of ASCII: another character as the nearest of them, 0 to show nothing. */
static int plain(unsigned u) {
    if (u >= 0x2500 && u < 0x2580) {            /* lines and corners */
        unsigned k = u - 0x2500;
        if (k == 0 || k == 1 || k == 4 || k == 5 || k == 8 || k == 9 || k == 0x4c || k == 0x4d || k == 0x50) return '-';
        if (k == 2 || k == 3 || k == 6 || k == 7 || k == 10 || k == 11 || k == 0x4e || k == 0x4f || k == 0x51) return '|';
        return '+';
    }
    if (u >= 0x2580 && u < 0x25a0) return u == 0x2591 ? ':' : '#';      /* blocks and shades */
    if ((u >= 0x300 && u < 0x370) || (u >= 0x200b && u < 0x2010) || (u >= 0xfe00 && u < 0xfe10)) return 0;
    switch (u) {
    case 0xa0: case 0x2002: case 0x2003: case 0x2009: return ' ';
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2212: return '-';
    case 0x2018: case 0x2019: case 0xb4: return '\'';
    case 0x201c: case 0x201d: case 0xab: case 0xbb: return '"';
    case 0x2022: case 0xb7: case 0x25cf: case 0x2219: return '*';
    case 0x2190: case 0x25c0: return '<';
    case 0x2192: case 0x25b6: case 0x276f: case 0x279c: return '>';
    case 0x2191: case 0x25b2: return '^';
    case 0x2193: case 0x25bc: return 'v';
    case 0x2026: return '.';
    case 0xd7: return 'x';
    }
    if (u >= 0xc0 && u < 0x180) {               /* a letter without its accent */
        static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy"
            "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
        return latin[u - 0xc0];
    }
    return '?';
}

static void csi(int c) {
    int a = S.p[0], n = a ? a : 1, b = S.np > 1 && S.p[1] ? S.p[1] : 1;
    if (S.priv) {
        if (c != 'h' && c != 'l') return;
        for (int i = 0; i < S.np; i++) {
            int on = c == 'h';
            if (S.p[i] == 25) S.hide = !on;
            else if (S.p[i] == 1) S.appkeys = on;
            else if (S.p[i] == 47 || S.p[i] == 1047 || S.p[i] == 1049) other_screen(on);
        }
        return;
    }
    if (c != 'm') S.wrap = 0;
    switch (c) {
    case 'A': S.y = clamp(S.y - n, ROWS - 1); break;
    case 'B': S.y = clamp(S.y + n, ROWS - 1); break;
    case 'C': S.x = clamp(S.x + n, COLS - 1); break;
    case 'D': S.x = clamp(S.x - n, COLS - 1); break;
    case 'G': S.x = clamp(n - 1, COLS - 1); break;
    case 'd': S.y = clamp(n - 1, ROWS - 1); break;
    case 'H': case 'f': S.y = clamp(n - 1, ROWS - 1); S.x = clamp(b - 1, COLS - 1); break;
    case 'J':
        for (int y = 0; y < ROWS; y++)
            if (a == 2 || a == 3 || (a == 0 && y > S.y) || (a == 1 && y < S.y)) blank(y, 0, COLS);
        /* fall through: and part of this row */
    case 'K': blank(S.y, a == 0 ? S.x : 0, a == 1 ? S.x + 1 : COLS); break;
    case 'm': sgr_all(); break;
    case 'E': S.y = clamp(S.y + n, ROWS - 1); S.x = 0; break;
    case 'F': S.y = clamp(S.y - n, ROWS - 1); S.x = 0; break;
    case 'a': S.x = clamp(S.x + n, COLS - 1); break;
    case 'e': S.y = clamp(S.y + n, ROWS - 1); break;
    case '`': S.x = clamp(n - 1, COLS - 1); break;
    case 'Z': for (; n > 0 && S.x; n--) S.x = (S.x - 1) & ~7; break;
    case 'L': case 'M':
        if (S.y >= S.top && S.y < S.bot) shift(S.y, S.bot, c == 'L' ? -n : n), S.x = 0;
        break;
    case 'S': shift(S.top, S.bot, n); break;
    case 'T': shift(S.top, S.bot, -n); break;
    case '@': case 'P': {
        int k = n > COLS - S.x ? COLS - S.x : n;
        struct cell *row = S.cell[S.y];
        size_t rest = (size_t)(COLS - S.x - k) * sizeof *row;
        if (c == '@') { memmove(row + S.x + k, row + S.x, rest); blank(S.y, S.x, S.x + k); }
        else { memmove(row + S.x, row + S.x + k, rest); blank(S.y, COLS - k, COLS); }
        break;
    }
    case 'X': blank(S.y, S.x, n > COLS - S.x ? COLS : S.x + n); break;
    case 'b': for (n = n > COLS * ROWS ? COLS * ROWS : n; n > 0 && S.last; n--) show(S.last); break;
    case 'r': {
        int top = clamp(n - 1, ROWS - 1), bot = S.np > 1 && S.p[1] ? clamp(S.p[1], ROWS) : ROWS;
        if (top + 1 >= bot) break;
        S.top = top;
        S.bot = bot;
        S.x = S.y = 0;
        break;
    }
    case 'c': if (!a) put_in("\x1b[?6c"); break;               /* what it is: a VT102 */
    case 's': S.sx = S.x; S.sy = S.y; break;
    case 'u': S.x = S.sx; S.y = S.sy; break;
    case 'n':
        if (a == 5) put_in("\x1b[0n");
        if (a == 6) {
            struct line l = {.n = 0};
            put_s(&l, "\x1b[");
            put_dec(&l, (u64)S.y + 1);
            put_s(&l, ";");
            put_dec(&l, (u64)S.x + 1);
            put_s(&l, "R");
            l.b[l.n] = 0;
            put_in(l.b);
        }
        break;
    }
}

static void put(unsigned char c) {
    if (S.esc == 1) {
        S.esc = 0;
        if (c == '[') { S.esc = 2; S.np = S.priv = 0; S.p[0] = S.p[1] = 0; }
        else if (c == '(') S.esc = 4;                           /* a character set: its name follows */
        else if (c == ')' || c == '*' || c == '+' || c == '#' || c == '%' || c == ' ') S.esc = 3;
        else if (c == ']' || c == 'P' || c == '_' || c == '^' || c == 'X') S.esc = 5;       /* a title and such, not shown */
        else if (c == '7') S.sx = S.x, S.sy = S.y;
        else if (c == '8') S.x = S.sx, S.y = S.sy, S.wrap = 0;
        else if (c == 'M') upline();
        else if (c == 'D') newline();
        else if (c == 'E') newline(), S.x = 0;
        else if (c == 'c') {
            other_screen(0);
            sgr(0);
            scroll_all();
            S.appkeys = S.lines = S.hide = S.wrap = S.x = S.y = 0;
            for (int y = 0; y < ROWS; y++) blank(y, 0, COLS);
        }
        return;
    }
    if (S.esc == 3) { S.esc = 0; return; }
    if (S.esc == 4) { S.esc = 0; S.lines = c == '0'; return; }
    if (S.esc == 5) {                                           /* up to BEL, or ESC and a backslash */
        if (c == 7 || c == 24) S.esc = 0;
        else if (c == 27) S.esc = 3;
        return;
    }
    if (S.esc == 2 && c >= 32) {
        if (c >= '0' && c <= '9') {
            if (!S.np) S.np = 1;
            int *p = &S.p[S.np - 1];
            if (*p < 10000) *p = *p * 10 + c - '0';
        } else if (c == ';' || c == ':') {
            if (!S.np) S.np = 1;
            if (S.np < 8) S.p[S.np++] = 0;
        } else if (c < '0') S.priv = 1;                         /* a sequence this one does not know */
        else if (c >= '<' && c <= '?') S.priv = 1;
        else if (c >= '@') { S.esc = 0; csi(c); }
        return;
    }
    if (c >= 128) {                                             /* part of a character of several bytes */
        if (c >= 192) {
            S.more = c >= 240 ? 3 : c >= 224 ? 2 : 1;
            S.rune = c & (63u >> S.more);
        } else if (S.more) {
            S.rune = S.rune << 6 | (c & 63);
            if (!--S.more) { int k = plain(S.rune); if (k) show(k); }
        }
        return;
    }
    S.more = 0;
    if (c == 27) S.esc = 1;
    else if (c == '\n' || c == 11 || c == 12) { S.wrap = 0; newline(); if (S.tio.c_oflag & OPOST) S.x = 0; }
    else if (c == '\r') S.x = 0, S.wrap = 0;
    else if (c == '\b') { if (S.x) S.x--; S.wrap = 0; }
    else if (c == '\t') S.x = clamp((S.x + 8) & ~7, COLS - 1);
    else if (c >= 32 && c != 127) {
        if (S.lines && c >= 0x60) c = (unsigned char)(c == 'q' || c == 'o' || c == 's' || c == 'p' || c == 'r' ? '-' : c == 'x' ? '|'
                                   : c == 'a' || c == '0' ? '#' : c == '~' ? '*' : c >= 'j' && c <= 'w' ? '+' : c);
        show(c);
    }
}

static long tty_write(const unsigned char *b, u64 n) {
    if (S.child) {
        for (u64 at = 0; at < n;) {
            long k = pipe_write(S.out, b + at, n - at, 1);
            if (k < 0) return at ? (long)at : -EIO;
            at += (u64)k;
        }
        return (long)n;
    }
    open_window();
    if (HISTORY && HISTORY->offset) { HISTORY->offset = 0; S.touched = ~0u; }
    S.printed = 1;
    for (u64 i = 0; i < n; i++) put(b[i]);
    draw();
    return (long)n;
}

/* ---- the terminal's keys ---- */

/* A key, as a terminal sends it. */
static void key(u64 k) {
    static const char *const seq[] = {"\x1b[A", "\x1b[B", "\x1b[C", "\x1b[D", "\x1b[H", "\x1b[F", "\x1b[3~", "\x1b[5~", "\x1b[6~"};
    k = KEY_UNSHIFTED(k);
    if (k >= KEY_UP && k <= KEY_PGDN) {
        char app[4] = "\x1bO";
        app[2] = seq[k - KEY_UP][2];
        put_in(S.appkeys && k < KEY_UP + 6 ? app : seq[k - KEY_UP]);
    }
    else if (k > 0 && k < 128) {
        char one[2] = {(char)(k == '\n' ? '\r' : k), 0};
        put_in(one);
    }
}

static void take(struct event e) {
    if (e.kind == EV_CLOSE) {
        say("window closed, exiting", "");
        exit_task();
    } else if (e.kind == EV_KEY) key(e.a);
    else if (e.kind == EV_COPY && e.b) put_in(e.a ? "\x18" : "\x03");       /* Ctrl-X, Ctrl-C: there is nothing to select */
    else if (e.kind == EV_PASTE) {
        char t[17] = {0};
        paste_text(e, t);
        put_in(t);
    }
}

/* Wait for input: for good, or `ms`. Whether there is any. */
static void pump(void);
static int wait_input(long ms) {
    if (S.child) {                              /* the first program puts them in the pipe */
        for (u64 end = millis() + (u64)(ms < 0 ? 0 : ms);;) {
            struct res r = ask(P_STATE, (u64)S.keys - 1, 0, 0);
            if (r.x[1] != P_OK || r.x[2] || (r.x[3] & STATE_NO_WRITER)) return 1;
            if (ms >= 0 && millis() >= end) return 0;
            sleep_ms(10);
        }
    }
    open_window();
    if (S.out && ms < 0) {                      /* a child may still print */
        while (!S.ilen) { pump(); if (!S.ilen) wait_input(20); }
        return 1;
    }
    u64 end = millis() + (u64)(ms < 0 ? 0 : ms);
    while (!S.ilen) {
        int d = S.dirty;
        S.dirty = 0;
        if (ms < 0) { take(app_wait(d)); continue; }
        struct event e = app_poll(d);
        if (e.kind != EV_NONE) { take(e); continue; }
        if (millis() >= end) return 0;
        sleep_ms(10);
    }
    return 1;
}

/* Ctrl-C among the keys that came: it stops the children, and is SIGINT here if the program
   catches that. Whether there was one. */
static int ctrl_c(void) {
    if (S.child || !S.ilen || (!S.out && !catches(SIGINT)) || !(modes()->c_lflag & ISIG)) return 0;
    for (int i = 0; i < S.ilen; i++)
        if (S.in[(S.ihead + i) % INPUT] == 3) {
            S.ilen = 0;
            tty_write((const unsigned char *)"^C\n", __leanos_shell ? 2 : 3);       /* a shell ends the line itself */
            u64 g = front_group();
            if (S.out) ask(P_KILL, g == 1 ? 0 : PROC_GROUP | g, SIGINT, 0);
            if (g == 1 && catches(SIGINT)) raise_here(SIGINT);
            return 1;
        }
    return 0;
}

static int next_in(void) {
    int c = S.in[S.ihead];
    S.ihead = (S.ihead + 1) % INPUT;
    S.ilen--;
    return c;
}

/* A line being typed, in canonical mode: drawn into the cells itself, since it may be longer than a
   row. (x0, y0) is where it starts. */
static struct {
    unsigned char b[LINE_MAX_];
    int len, pos, at;                           /* at: how much of a finished line was read */
    int x0, y0, shown;
    char past[NHIST][HIST_LINE], draft[HIST_LINE];
    int npast, back;                            /* back: how many lines up from the draft */
} L;

/* Draw it from character `from` on, and the cursor in its place. */
static void line_show(int from) {
    if (!(S.tio.c_lflag & ECHO)) return;
    int end = L.x0 + (L.len > L.shown ? L.len : L.shown);
    for (; L.y0 + (L.x0 + L.len) / COLS > ROWS - 1; L.y0--) shift(0, ROWS, 1);
    for (int k = L.x0 + from; k < end; k++) {
        int y = L.y0 + k / COLS, i = k - L.x0;
        if (y < 0 || y >= ROWS) continue;
        unsigned char c = i < L.len ? L.b[i] : ' ';
        S.cell[y][k % COLS] = (struct cell){c < 32 ? ' ' : c, S.fg, S.bg, S.bold};
        S.touched |= 1u << y;
    }
    L.shown = L.len;
    S.wrap = 0;
    S.x = (L.x0 + L.pos) % COLS;
    S.y = clamp(L.y0 + (L.x0 + L.pos) / COLS, ROWS - 1);
    draw();
}
static void line_cut(int from, int to) {
    memmove(L.b + from, L.b + to, (size_t)(L.len - to));
    L.len -= to - from;
    L.pos = from;
    line_show(from);
}
static void line_set(const char *t) {
    L.len = L.pos = (int)strlen(t);
    memcpy(L.b, t, (size_t)L.len);
    line_show(0);
}
/* Another line from before: `by` 1 further back, -1 nearer. */
static void line_past(int by) {
    int to = L.back + by;
    if (to < 0 || to > L.npast || to > NHIST) return;
    if (!L.back) {
        int n = L.len < HIST_LINE - 1 ? L.len : HIST_LINE - 1;
        memcpy(L.draft, L.b, (size_t)n);
        L.draft[n] = 0;
    }
    L.back = to;
    line_set(to ? L.past[(L.npast - to) % NHIST] : L.draft);
}
static void line_keep(void) {
    if (!L.len || L.len >= HIST_LINE || !(S.tio.c_lflag & ECHO)) return;
    L.b[L.len] = 0;
    if (L.npast && !strcmp(L.past[(L.npast - 1) % NHIST], (char *)L.b)) return;
    strcpy(L.past[L.npast++ % NHIST], (char *)L.b);
}

/* Complete a simple unquoted word. Insert only shell-safe names, never evaluate
   input or run a command. Ambiguous names extend only as far as they agree. */
static int name_of(const char *from, char to[FS_PATH_MAX + 1]);
static void complete_word(void) {
    int start = L.pos;
    if (start < L.len && L.b[start] != ' ') return;
    while (start && L.b[start - 1] != ' ') start--;
    int len = L.pos - start;
    if (!len || len > FS_PATH_MAX) return;
    char word[FS_PATH_MAX + 1], dir[FS_PATH_MAX + 1];
    memcpy(word, L.b + start, (size_t)len);
    word[len] = 0;
    const char *safe = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-+";
    char *base = strrchr(word, '/');
    if (base) {
        *base++ = 0;
        if (!name_of(*word ? word : "/", dir)) return;
    } else {
        base = word;
        strcpy(dir, start ? S.cwd : "bin");
    }
    int prefix = (int)strlen(base), matches = 0, common = 0;
    char suffix[FS_NAME_MAX + 2];
    for (u64 off = 0, total = 0;;) {
        long got = fs_list_dir(&S.fs, dir, off, &total);
        if (got <= 0) return;
        const struct fs_entry *e = fs_entries(&S.fs);
        for (long i = 0; i < got; i++) {
            const char *name = e[i].name;
            if ((*name == '.' && *base != '.') || strncmp(name, base, (size_t)prefix)) continue;
            if (name[strspn(name, safe)]) continue;
            const char *rest = name + prefix;
            if (!matches++) {
                strcpy(suffix, rest);
                common = (int)strlen(rest);
                if (e[i].kind == FS_DIR) suffix[common++] = '/';
            } else {
                int k = 0;
                while (k < common && rest[k] == suffix[k]) k++;
                common = k;
            }
        }
        off += (u64)got;
        if (off >= total) break;
    }
    if (matches == 1 && L.pos == L.len && (!common || suffix[common - 1] != '/')) suffix[common++] = ' ';
    if (!common || L.len + common > LINE_MAX_ - 2) return;
    int at = L.pos;
    memmove(L.b + at + common, L.b + at, (size_t)(L.len - at));
    memcpy(L.b + at, suffix, (size_t)common);
    L.len += common;
    L.pos += common;
    line_show(at);
}

/* One key of it. 1 the line is done, 2 the input is at its end. `mine`: it is for this program, not
   for a child, and the arrows bring its lines back. */
static int line_key(int c, int mine) {
    int shell = mine && HISTORY && !S.alt.on && (S.tio.c_lflag & ECHO);
    if (c == 27) {
        if (!S.ilen || (c = next_in()) != '[') return 0;
        int n = 0;
        while (S.ilen && (c = next_in()) < '@') if (c >= '0' && c <= '9') n = c - '0';
        if (shell && c == '~' && (n == 5 || n == 6)) {
            /* Two rows overlap so you can keep your place. */
            HISTORY->offset = clamp(HISTORY->offset + (n == 5 ? ROWS - 2 : 2 - ROWS), HISTORY->count);
            S.touched = ~0u;
            draw();
            return 0;
        }
        c = c == 'A' ? 16 : c == 'B' ? 14 : c == 'C' ? 6 : c == 'D' ? 2 : c == 'H' ? 1 : c == 'F' ? 5 : c == '~' && n == 3 ? 256 : 0;
    }
    if (shell && HISTORY->offset) {
        HISTORY->offset = 0;
        S.touched = ~0u;
        draw();
    }
    if (shell && c == 9) { complete_word(); return 0; }
    if (shell && c == 12) {
        if (L.y0 > 0) shift(0, ROWS, L.y0);
        L.y0 = 0;
        line_show(0);
        return 0;
    }
    if (c == 4 && !L.len) return 2;
    if (c == 4) c = 256;
    int word = L.pos;
    switch (c) {
    case '\r': case '\n':
        if (mine) line_keep();
        L.pos = L.len;
        line_show(L.len);
        L.b[L.len++] = '\n';
        if (S.tio.c_lflag & ECHO) tty_write((const unsigned char *)"\n", 1);
        return 1;
    case 1: L.pos = 0; break;
    case 5: L.pos = L.len; break;
    case 2: if (L.pos) L.pos--; break;
    case 6: if (L.pos < L.len) L.pos++; break;
    case 8: case 127: if (L.pos) line_cut(L.pos - 1, L.pos); return 0;
    case 256: if (L.pos < L.len) line_cut(L.pos, L.pos + 1); return 0;
    case 11: L.len = L.pos; break;
    case 21: line_cut(0, L.pos); return 0;
    case 23:
        while (word && L.b[word - 1] == ' ') word--;
        while (word && L.b[word - 1] != ' ') word--;
        line_cut(word, L.pos);
        return 0;
    case 16: if (mine) line_past(1); return 0;
    case 14: if (mine) line_past(-1); return 0;
    default:
        if ((c < 32 && c != '\t') || c > 255 || L.len >= LINE_MAX_ - 2) return 0;
        memmove(L.b + L.pos + 1, L.b + L.pos, (size_t)(L.len - L.pos));
        L.b[L.pos++] = (unsigned char)c;
        L.len++;
        line_show(L.pos - 1);
        return 0;
    }
    line_show(L.pos < L.len ? L.pos : L.len);
    return 0;
}

static long tty_read(unsigned char *b, u64 n, int mine) {
    if (!n) return 0;
    if (S.child) {
        if (ask(P_GROUP, 0, 0, 0).x[2] != front_group()) return -EIO;     /* a job in the background */
        struct termios *t = modes();
        if (!(t->c_lflag & ICANON) && !t->c_cc[VMIN] && !wait_input(t->c_cc[VTIME] * 100)) return 0;
        long k = pipe_read(S.keys, b, n, 1);
        return k < 0 ? 0 : k;
    }
    modes();
    if (!(S.tio.c_lflag & ICANON)) {
        int min = S.tio.c_cc[VMIN], tenths = S.tio.c_cc[VTIME];
        do {
            if (!wait_input(min ? -1 : tenths * 100)) return 0;
            if (ctrl_c() && (heard() || !mine)) return -EINTR;
        } while (!S.ilen);
        u64 k = 0;
        while (k < n && S.ilen) {
            int c = next_in();
            b[k++] = (unsigned char)(c == '\r' && (S.tio.c_iflag & ICRNL) ? '\n' : c);
        }
        return (long)k;
    }
    if (L.at == L.len) {
        L.at = L.len = L.pos = L.shown = L.back = 0;
        open_window();
        S.appkeys = S.lines = 0;                /* left on by a program that was stopped */
        scroll_all();
        if (S.wrap) { S.wrap = 0; S.x = 0; newline(); }
        int x = L.x0 = S.x, y = L.y0 = S.y;
        for (int done = 0; !done;) {
            wait_input(-1);
            if (ctrl_c()) {
                L.at = L.len = L.pos = L.shown = 0;
                if (heard() || !mine) return -EINTR;
                x = L.x0 = S.x, y = L.y0 = S.y;
                continue;
            }
            if (S.x != x || S.y != y) { L.x0 = S.x; L.y0 = S.y; L.shown = 0; line_show(0); }     /* a child printed */
            done = line_key(next_in(), mine);
            x = S.x, y = S.y;
            if (done == 2) return 0;
        }
    }
    u64 k = 0;
    while (k < n && L.at < L.len) b[k++] = L.b[L.at++];
    return (long)k;
}

/* What the first program does for its children while it waits: draw what they printed, and
   hand them what is typed, a line once one of them reads, or key by key when the terminal is raw.
   Ctrl-C stops them all. */
static void pump(void) {
    if (S.child || !S.out) return;
    static unsigned char b[2048];
    for (long k; (k = pipe_read(S.out, b, sizeof b, 0)) > 0;) tty_write(b, (u64)k);
    if (!S.open) return;
    int d = S.dirty;
    S.dirty = 0;
    for (struct event e; e = app_poll(d), e.kind != EV_NONE; d = 0) take(e);
}
static void hand_keys(void) {
    if (S.child || !S.out || !S.ilen) {
        if (S.child || !S.out) return;
        struct res r = ask(P_STATE, (u64)S.keys - 1, 0, 0);
        if (S.open || !(r.x[3] & STATE_READER_WAITS)) return;
        open_window();                          /* a child reads: there must be a window to type in */
        return;
    }
    if (ctrl_c()) return;
    struct termios *t = modes();
    unsigned char b[256];
    if (t->c_lflag & ICANON) {
        if (!(ask(P_STATE, (u64)S.keys - 1, 0, 0).x[3] & STATE_READER_WAITS)) return;
        long k = tty_read(b, sizeof b, 0);
        if (k >= 0) pipe_write(S.keys, b, (u64)k, 0);
    } else {
        t->c_cc[VMIN] = 1;
        long k = tty_read(b, sizeof b, 0);
        if (k > 0) pipe_write(S.keys, b, (u64)k, 0);
    }
}

/* Wait a little for something a child does, serving its terminal meanwhile. */
static void serve_children(void) {
    pump();
    hand_keys();
    sleep_ms(10);
}

/* ---- files ---- */

static long err_of(u64 st) {
    switch (st) {
    case FS_OK: return 0;
    case FS_NOT_FOUND: return -ENOENT;
    case FS_FULL: return -ENOSPC;
    case FS_EXISTS: return -EEXIST;
    case FS_NOT_EMPTY: return -ENOTEMPTY;
    case FS_NOT_DIR: return -ENOTDIR;
    case FS_IS_DIR: return -EISDIR;
    case FS_DENIED: return -EACCES;
    case FS_BAD: return -EINVAL;
    default: return -EIO;
    }
}

/* A Unix name as the file server's: no "." or "..", and no // . 0 if it is too long. */
static int name_in(const char *base, const char *from, char to[FS_PATH_MAX + 1]) {
    int n = 0;
    if (from[0] != '/') for (; base[n]; n++) to[n] = base[n];
    while (*from) {
        while (*from == '/') from++;
        int k = 0;
        while (from[k] && from[k] != '/') k++;
        if (k == 1 && from[0] == '.') { from += k; continue; }
        if (k == 2 && from[0] == '.' && from[1] == '.') {
            while (n && to[n - 1] != '/') n--;
            if (n) n--;
            from += k;
            continue;
        }
        if (!k) break;
        if (n + (n > 0) + k > FS_PATH_MAX) return 0;
        if (n) to[n++] = '/';
        while (k--) to[n++] = *from++;
    }
    to[n] = 0;
    return 1;
}

static int name_of(const char *from, char to[FS_PATH_MAX + 1]) { return name_in(S.cwd, from, to); }

static long stat_of(const char *path, u64 *size, u64 *kind) {
    fs_path(&S.fs, path);
    struct res r = fs_call(&S.fs, FS_STAT, 0);
    *size = r.x[2];
    *kind = r.x[3];
    return err_of(r.x[1]);
}

static struct file *file_of(long fd) {
    return fd >= 0 && fd < NFDS && S.fd[fd] ? &S.f[S.fd[fd] - 1] : 0;
}

/* A name as the ...at() calls give it: from the folder open at `dir`, or the one the program is in. */
static long name_at(long dir, const char *from, char to[FS_PATH_MAX + 1]) {
    struct file *d = (int)dir == AT_FDCWD || from[0] == '/' ? 0 : file_of(dir);
    if ((int)dir != AT_FDCWD && from[0] != '/' && !d) return -EBADF;
    if (d && d->type != T_DIR) return -ENOTDIR;
    return name_in(d ? d->path : S.cwd, from, to) ? 0 : -ENAMETOOLONG;
}

/* A descriptor, the first free from `from`, for file k. */
static long fd_for(int k, long from) {
    for (long fd = from < 0 ? NFDS : from; fd < NFDS; fd++)
        if (!S.fd[fd]) {
            S.fd[fd] = (unsigned char)(k + 1);
            S.f[k].refs++;
            return fd;
        }
    return -EMFILE;
}

static int free_file(void) {
    int k = 0;
    while (k < NFILES && S.f[k].type) k++;
    return k < NFILES ? k : -1;
}

static long do_close(long fd) {
    struct file *f = file_of(fd);
    if (!f) return -EBADF;
    S.fd[fd] = 0;
    S.closing &= ~(1u << fd);
    if (--f->refs) return 0;
    if (f->obj) ask(P_CLOSE, (u64)f->obj - 1, f->type != T_PIPE ? 3 : (f->flags & O_ACCMODE) == O_WRONLY ? 2 : 1, 0);
    f->obj = 0;
    if (f->type == T_SOCK && f->path[0] && S.conn) {
        net_call(&S.net, NET_CLOSE, (u64)S.conn - 1, 0);
        S.conn = 0;
    }
    f->type = T_FREE;
    return 0;
}

static long do_open(long dir, const char *name, long flags) {
    int k = free_file();
    if (k < 0) return -EMFILE;
    struct file *f = &S.f[k];
    if (!strcmp(name, "/dev/tty")) return S.f[0].type ? fd_for(0, 0) : -ENXIO;
    if (!strcmp(name, "/dev/null") || !strcmp(name, "/dev/log")) {      /* the log: the serial console, a line at a time */
        long fd = fd_for(k, 0);
        if (fd >= 0) *f = (struct file){.type = name[5] == 'n' ? T_NULL : T_LOG, .refs = 1, .flags = (int)(flags & O_ACCMODE)};
        return fd;
    }
    u64 size = 0, kind = FS_DIR;
    long e = name_at(dir, name, f->path);
    if (e) return e;
    e = f->path[0] ? stat_of(f->path, &size, &kind) : 0;
    if (e == -ENOENT && (flags & O_CREAT)) { kind = FS_FILE; e = err_of(fs_write(&S.fs, f->path, "", 0)); }
    else if (e == 0 && (flags & O_CREAT) && (flags & O_EXCL)) return -EEXIST;
    else if (e == 0 && kind == FS_DIR && (flags & O_ACCMODE) != O_RDONLY) return -EISDIR;
    else if (e == 0 && kind != FS_DIR && (flags & O_DIRECTORY)) return -ENOTDIR;
    else if (e == 0 && (flags & O_TRUNC) && (flags & O_ACCMODE) != O_RDONLY) e = err_of(fs_write(&S.fs, f->path, "", 0));
    if (e) return e;
    long fd = fd_for(k, 0);
    if (fd < 0) return fd;
    f->type = kind == FS_DIR ? T_DIR : T_FILE;
    f->flags = (int)(flags & (O_ACCMODE | O_APPEND));
    f->off = 0;
    f->obj = 0;
    if (flags & O_CLOEXEC) S.closing |= 1u << fd;
    return fd;
}

/* Entries of the folder at fd, from the one it is at: "." and "..", then the file server's. */
static long do_getdents(long fd, char *b, u64 n) {
    struct file *f = file_of(fd);
    if (!f) return -EBADF;
    if (f->type != T_DIR) return -ENOTDIR;
    u64 done = 0;
    for (;;) {
        long got = 1;
        const struct fs_entry *e = 0;
        if (f->off >= 2) {
            got = fs_list_dir(&S.fs, f->path, f->off - 2, 0);
            if (got < 0) return done ? (long)done : -EACCES;
            e = fs_entries(&S.fs);
        }
        if (!got) return (long)done;
        for (long i = 0; i < got; i++) {
            const char *name = e ? e[i].name : f->off ? ".." : ".";
            u64 len = (offsetof(struct dirent, d_name) + strlen(name) + 1 + 7) & ~7UL;
            if (done + len > n) return done ? (long)done : -EINVAL;
            struct dirent *d = (struct dirent *)(b + done);
            d->d_ino = f->off + 1;
            d->d_off = (off_t)++f->off;
            d->d_reclen = (unsigned short)len;
            d->d_type = !e || e[i].kind == FS_DIR ? DT_DIR : DT_REG;
            strcpy(d->d_name, name);
            done += len;
        }
    }
}

/* ---- the network ----

   The service (user/net.h) looks up names itself and gives a program one TCP connection at a
   time, if it was started with `run -net`. So getaddrinfo looks nothing up: it answers an
   address of 198.18.0.0/16, a range no real host has, that stands for the name, and connect
   sends the service the name. A name that does not exist is found out by connect. */

#define STAND_IN 0xc6120000u                    /* 198.18.0.0 */

static long net_err(u64 st) {
    switch (st) {
    case NET_OK: return 0;
    case NET_DENIED: return -EACCES;
    case NET_NO_HOST: return -EHOSTUNREACH;
    case NET_NO_ANSWER: return -ETIMEDOUT;
    case NET_BUSY: return -EAGAIN;
    case NET_BAD: return -EINVAL;
    case NET_NO_DEVICE: case NET_NO_ADDRESS: case NET_NO_SERVICE: case NET_NO_CABLE: return -ENETUNREACH;
    default: return -EIO;
    }
}

static struct file *sock_of(long fd) {
    struct file *f = file_of(fd);
    return f && f->type == T_SOCK ? f : 0;
}

static long do_connect(long fd, const struct sockaddr_in *to, u64 len) {
    struct file *f = sock_of(fd);
    if (!f) return file_of(fd) ? -ENOTSOCK : -EBADF;
    if (len < sizeof *to || to->sin_family != AF_INET) return -EAFNOSUPPORT;
    if (f->path[0]) return -EISCONN;
    if (S.conn) return -EMFILE;                 /* the service's one connection is another socket's */
    unsigned ip = ntohl(to->sin_addr.s_addr), port = ntohs(to->sin_port);
    char text[NET_TEXT_MAX];
    struct line l = {.n = 0};
    if (ip >> 16 == STAND_IN >> 16) {
        if ((ip & 0xffff) >= (unsigned)S.nhost) return -EHOSTUNREACH;
        strcpy(text, S.host[ip & 0xffff]);
    } else {
        for (int i = 24; i >= 0; i -= 8) { put_dec(&l, ip >> i & 255); if (i) put_s(&l, "."); }
        l.b[l.n] = 0;
        strcpy(text, l.b);
    }
    l.n = 0;
    put_s(&l, ":");
    put_dec(&l, port);
    l.b[l.n] = 0;
    strcat(text, l.b);
    struct res r = net_call(&S.net, NET_OPEN, 0, text);
    if (r.x[1] != NET_OK) return net_err(r.x[1]);
    S.conn = (int)r.x[2] + 1;
    S.conn_end = S.netlen = S.nethead = 0;
    strncpy(f->path, text, FS_PATH_MAX);
    f->off = (u64)ip << 16 | port;
    return 0;
}

/* Take in what came, if nothing is waiting to be read. 1 once there is something to say:
   bytes, the end, or an error. */
static int net_fill(void) {
    if (S.netlen || S.conn_end || !S.conn) return 1;
    struct res r = net_call(&S.net, NET_RECV, ((u64)S.conn - 1) | (u64)NETIN << 8, 0);
    if (r.x[1] != NET_OK) { S.conn_end = 2; return 1; }
    S.nethead = 0;
    S.netlen = (int)(r.x[2] < NETIN ? r.x[2] : NETIN);
    memcpy(S.netin, net_data(&S.net), (size_t)S.netlen);
    if (!S.netlen) S.conn_end = (int)r.x[3];
    return S.netlen || S.conn_end;
}

/* A moment, in which the window's close button is still heard. */
static void breathe(u64 ms) {
    if (S.open) {
        struct event ev = app_poll(S.dirty);
        S.dirty = 0;
        if (ev.kind != EV_NONE) take(ev);
    }
    sleep_ms(ms);
}

static long sock_read(struct file *f, char *b, u64 n, long flags) {
    if (!f->path[0]) return -ENOTCONN;
    u64 done = 0;
    while (n) {
        while (!net_fill()) {
            if ((f->flags & O_NONBLOCK) || (flags & MSG_DONTWAIT)) return done ? (long)done : -EAGAIN;
            breathe(1);
        }
        if (!S.netlen) return done ? (long)done : S.conn_end == 2 ? -ECONNRESET : 0;
        u64 k = (u64)S.netlen < n - done ? (u64)S.netlen : n - done;
        memcpy(b + done, S.netin + S.nethead, k);
        done += k;
        if (flags & MSG_PEEK) break;
        S.nethead += (int)k;
        S.netlen -= (int)k;
        if (done == n || !(flags & MSG_WAITALL)) break;
    }
    return (long)done;
}

static long sock_write(struct file *f, const char *b, u64 n) {
    if (!f->path[0]) return -ENOTCONN;
    if (!S.conn || S.conn_end == 2) return -EPIPE;
    for (u64 done = 0; done < n;) {
        u64 k = n - done < NET_SEND_MAX ? n - done : NET_SEND_MAX;
        if (!S.net.cap) net_call(&S.net, NET_INFO, 0, 0);          /* makes the buffer's capability */
        memcpy(S.net.buf + NET_DATA_OFF, b + done, k);
        struct res r = net_call(&S.net, NET_SEND, ((u64)S.conn - 1) | k << 8, 0);
        if (r.x[1] != NET_OK) { S.conn_end = 2; return done ? (long)done : -EPIPE; }
        done += k;
    }
    return (long)n;
}

int getaddrinfo(const char *restrict host, const char *restrict serv, const struct addrinfo *restrict hint,
                struct addrinfo **restrict out) {
    struct both { struct addrinfo a; struct sockaddr_in sa; } *p;
    unsigned long port = 0;
    unsigned ip = INADDR_LOOPBACK;
    if (!host && !serv) return EAI_NONAME;
    if (hint && hint->ai_family != AF_UNSPEC && hint->ai_family != AF_INET) return EAI_FAMILY;
    if (serv) {
        char *end;
        port = strtoul(serv, &end, 10);
        if (*end || end == serv) {
            if (!strcmp(serv, "http")) port = 80;
            else if (!strcmp(serv, "https")) port = 443;
            else return EAI_SERVICE;
        }
        if (port > 65535) return EAI_SERVICE;
    }
    if (host) {
        struct in_addr a;
        if (inet_aton(host, &a)) ip = ntohl(a.s_addr);
        else {
            if (hint && (hint->ai_flags & AI_NUMERICHOST)) return EAI_NONAME;
            u64 n = strlen(host);
            if (!n || n >= sizeof S.host[0]) return EAI_NONAME;
            for (u64 i = 0; i < n; i++) if (host[i] <= ' ' || host[i] == '/' || host[i] == ':' || host[i] > '~') return EAI_NONAME;
            int k = 0;
            while (k < S.nhost && strcmp(S.host[k], host)) k++;
            if (k == NHOSTS) return EAI_MEMORY;
            if (k == S.nhost) strcpy(S.host[S.nhost++], host);
            ip = STAND_IN | (unsigned)k;
        }
    }
    if (!(p = calloc(1, sizeof *p))) return EAI_MEMORY;
    p->sa.sin_family = AF_INET;
    p->sa.sin_port = htons((unsigned short)port);
    p->sa.sin_addr.s_addr = htonl(ip);
    p->a = (struct addrinfo){.ai_family = AF_INET, .ai_socktype = hint && hint->ai_socktype ? hint->ai_socktype : SOCK_STREAM,
                             .ai_protocol = IPPROTO_TCP, .ai_addrlen = sizeof p->sa, .ai_addr = (struct sockaddr *)&p->sa};
    *out = &p->a;
    return 0;
}
void freeaddrinfo(struct addrinfo *p) { free(p); }

struct hostent *gethostbyname(const char *name) {
    static struct hostent h;
    static struct in_addr ip;
    static char *list[2], *none[1];
    struct addrinfo *a;
    if (getaddrinfo(name, "0", 0, &a)) { h_errno = HOST_NOT_FOUND; return 0; }
    ip = ((struct sockaddr_in *)(void *)a->ai_addr)->sin_addr;
    freeaddrinfo(a);
    list[0] = (char *)&ip;
    h = (struct hostent){.h_name = (char *)name, .h_aliases = none, .h_addrtype = AF_INET, .h_length = 4, .h_addr_list = list};
    return &h;
}

/* A pipe's end. The first program does not wait in the server: its children may need the
   terminal before they write or read. */
static long pipe_io(struct file *f, char *b, u64 n, int writes) {
    if ((f->flags & O_ACCMODE) != (writes ? O_WRONLY : O_RDONLY)) return -EBADF;
    int how = !(f->flags & O_NONBLOCK) && S.child;
    for (u64 done = 0; n;) {
        long k = writes ? pipe_write(f->obj, b + done, n - done, how) : pipe_read(f->obj, b, n, how);
        if (k == -EAGAIN && !(f->flags & O_NONBLOCK)) {
            serve_children();
            if (heard()) return done ? (long)done : -EINTR;
            continue;
        }
        if (k == -EPIPE && (S.child || catches(SIGPIPE))) raise_here(SIGPIPE);
        if (k < 0) return done ? (long)done : k;
        done += (u64)k;
        if (!writes || done == n || (f->flags & O_NONBLOCK)) return (long)done;
    }
    return 0;
}

/* Where an open file is: once shared with a child, the process server knows. */
static u64 *place(struct file *f) {
    if (f->obj) f->off = shared(f->obj);
    return &f->off;
}
static void moved(struct file *f) { if (f->obj) share(f->obj, f->off); }

static long do_read(long fd, char *b, u64 n) {
    struct file *f = file_of(fd);
    if (!f) return -EBADF;
    if (f->type == T_PIPE) return pipe_io(f, b, n, 0);
    if (f->type == T_NULL || f->type == T_LOG) return 0;
    if (f->type == T_TTY) return tty_read((unsigned char *)b, n, 1);
    if (f->type == T_SOCK) return sock_read(f, b, n, 0);
    if (f->type == T_DIR) return -EISDIR;
    if ((f->flags & O_ACCMODE) == O_WRONLY) return -EBADF;
    u64 done = 0;
    place(f);
    while (done < n) {
        fs_path(&S.fs, f->path);
        fs_offset(&S.fs, f->off);
        struct res r = fs_call(&S.fs, FS_READ, 0);
        if (r.x[1] != FS_OK) {
            if (done) moved(f);
            return done ? (long)done : err_of(r.x[1]);
        }
        u64 k = r.x[2] < n - done ? r.x[2] : n - done;
        if (!k) break;
        memcpy(b + done, fs_data(&S.fs), k);
        f->off += k;
        done += k;
    }
    moved(f);
    return (long)done;
}

/* A program that only prints hears its window's close button and Ctrl-C all the same. */
static void look_at_keys(void) {
    if (S.child || !S.open || millis() < S.polled + 50) return;
    S.polled = millis();
    for (struct event e; e = app_poll(S.dirty), S.dirty = 0, e.kind != EV_NONE;) take(e);
    ctrl_c();
}

static long do_write(long fd, const char *b, u64 n) {
    struct file *f = file_of(fd);
    if (!f) return -EBADF;
    if (f->type == T_TTY) {
        look_at_keys();
        return tty_write((const unsigned char *)b, n);
    }
    if (f->type == T_PIPE) return pipe_io(f, (char *)b, n, 1);
    if (f->type == T_NULL) return (long)n;
    if (f->type == T_LOG) {
        char l[160];
        for (u64 i = 0, k = 0; i < n; i++) {
            if (b[i] != '\n') l[k++] = b[i] >= 32 && b[i] < 127 ? b[i] : '?';
            if (k && (b[i] == '\n' || k == sizeof l - 1 || i == n - 1)) { l[k] = 0; k = 0; say(l, ""); }
        }
        return (long)n;
    }
    if (f->type == T_SOCK) return sock_write(f, b, n);
    if ((f->flags & O_ACCMODE) == O_RDONLY) return -EBADF;
    place(f);
    if (f->flags & O_APPEND) {
        u64 kind;
        long e = stat_of(f->path, &f->off, &kind);
        if (e) return e;
    }
    for (u64 done = 0; done < n;) {
        u64 k = n - done < FS_CHUNK ? n - done : FS_CHUNK;
        long e = err_of(fs_write_at(&S.fs, f->path, f->off, b + done, k));
        if (e) {                                /* what was written stays written */
            if (done) moved(f);
            return done ? (long)done : e;
        }
        f->off += k;
        done += k;
    }
    moved(f);
    return (long)n;
}

/* The file server sets a file's whole content or writes into it, and has no request to cut
   one short: what stays is read back first, past the heap's end if it is more than a request. */
static long do_truncate(long fd, u64 len) {
    struct file *f = file_of(fd);
    if (!f || f->type != T_FILE || (f->flags & O_ACCMODE) == O_RDONLY) return -EINVAL;
    u64 size, kind, at = f->off;
    long e = stat_of(f->path, &size, &kind);
    if (e || len == size) return e;
    char *keep = (char *)S.brk;
    u64 room = HEAP_END - S.brk;
    int access = f->flags;
    if (len < size) {
        if (len > room) { f->flags = access; return -ENOSPC; }
        f->off = 0;
        f->flags = O_RDWR;
        e = do_read(fd, keep, len);
        if (e == (long)len && !(e = err_of(fs_write(&S.fs, f->path, "", 0)))) {
            f->off = 0;
            e = do_write(fd, keep, len);
        }
        e = e == (long)len ? 0 : e < 0 ? e : -EIO;
    } else {
        static const char zeros[256];
        f->flags = O_RDWR;
        for (f->off = size, e = 0; e == 0 && f->off < len;) {
            long k = do_write(fd, zeros, len - f->off < sizeof zeros ? len - f->off : sizeof zeros);
            if (k < 0) e = k;
        }
    }
    f->flags = access;
    f->off = at;
    moved(f);
    return e;
}

static void fill_stat(struct kstat *s, u64 size, u64 kind) {
    memset(s, 0, sizeof *s);
    s->st_mode = kind == FS_DIR ? S_IFDIR | 0755 : kind ? S_IFREG | 0644 : S_IFCHR | 0620;
    s->st_nlink = 1;
    s->st_size = (off_t)size;
    s->st_blksize = 4096;
    s->st_blocks = (blkcnt_t)((size + 511) / 512);
}

/* A file's number: its path's hash. Programs tell files apart by it (cp, du). */
static void fill_ino(struct kstat *s, const char *path) {
    u64 h = 0xcbf29ce484222325UL;
    for (; *path; path++) h = (h ^ (unsigned char)*path) * 0x100000001b3UL;
    s->st_ino = h | 1;
    s->st_dev = 1;
}

static long do_ioctl(long fd, u64 op, void *arg) {
    struct file *f = file_of(fd);
    if (!f) return -EBADF;
    if (op == FIONREAD) { *(int *)arg = f->type == T_SOCK ? (net_fill(), S.netlen) : f->type == T_TTY ? S.ilen : f->type == T_PIPE ? (int)ask(P_STATE, (u64)f->obj - 1, 0, 0).x[2] : 0; return 0; }
    if (op == FIONBIO) { f->flags = *(int *)arg ? f->flags | O_NONBLOCK : f->flags & ~O_NONBLOCK; return 0; }
    if (f->type != T_TTY) return -ENOTTY;
    if (op == TIOCGWINSZ) {
        *(struct winsize *)arg = (struct winsize){.ws_row = ROWS, .ws_col = COLS, .ws_xpixel = WW, .ws_ypixel = WH};
        return 0;
    }
    if (op == TIOCGPGRP) { *(int *)arg = (int)front_group(); return 0; }
    if (op == TIOCSPGRP) {
        S.front_group = (u64)*(int *)arg;
        if (S.front) share(S.front, S.front_group);
        return 0;
    }
    if (op == TCGETS) { memcpy(arg, modes(), offsetof(struct termios, c_cc) + 19); return 0; }   /* the kernel's NCCS */
    if (op >= TCSETS && op <= TCSETSF) {
        memcpy(&S.tio, arg, offsetof(struct termios, c_cc) + 19);
        if (S.modes) share(S.modes, modes_of(&S.tio));
        if (!(S.tio.c_lflag & ICANON)) S.raw_used = 1;
        if (op == TCSETSF) S.ilen = 0;
        return 0;
    }
    return -ENOTTY;
}

/* ---- processes ---- */

/* A process other than the first ends with an answer for whoever waits for it. */
__attribute__((noreturn)) static void end_process(int status) {
    ask(P_EXIT, (u64)status, 0, 0);
    exit_task();
    for (;;) {}
}

/* Where a fork goes on, in the parent and in its copy: like setjmp, with the thread pointer.
   0 the first time, the copy's process number in the copy. */
__attribute__((used)) u64 __leanos_fork_point[23];
__attribute__((returns_twice)) u64 __leanos_fork_here(void);
/* fork_child: the copy's first instructions after START's answer (x2: its number). Nothing on
   the stack is its own yet. Both in assembly of their own, which the compiler cannot see into. */
void __leanos_fork_child(void);
__asm__(".section .text.leanos_fork,\"ax\"\n.global __leanos_fork_here, __leanos_fork_child\n"
        "__leanos_fork_here:\n adrp x0, __leanos_fork_point\n add x0, x0, :lo12:__leanos_fork_point\n"
        "stp x19, x20, [x0]\n stp x21, x22, [x0, #16]\n stp x23, x24, [x0, #32]\n stp x25, x26, [x0, #48]\n"
        "stp x27, x28, [x0, #64]\n stp x29, x30, [x0, #80]\n mov x9, sp\n mrs x10, tpidr_el0\n stp x9, x10, [x0, #96]\n"
        "stp d8, d9, [x0, #112]\n stp d10, d11, [x0, #128]\n stp d12, d13, [x0, #144]\n stp d14, d15, [x0, #160]\n"
        "mov x0, #0\n ret\n"
        "__leanos_fork_child:\n adrp x0, __leanos_fork_point\n add x0, x0, :lo12:__leanos_fork_point\n"
        "ldp x19, x20, [x0]\n ldp x21, x22, [x0, #16]\n ldp x23, x24, [x0, #32]\n ldp x25, x26, [x0, #48]\n"
        "ldp x27, x28, [x0, #64]\n ldp x29, x30, [x0, #80]\n ldp x9, x10, [x0, #96]\n mov sp, x9\n msr tpidr_el0, x10\n"
        "ldp d8, d9, [x0, #112]\n ldp d10, d11, [x0, #128]\n ldp d12, d13, [x0, #144]\n ldp d14, d15, [x0, #160]\n"
        "mov x0, x2\n ret\n.text\n");

/* The fonts, the heap's second part and the two servers' buffer: what a program maps when it starts,
   and a copy for itself. */
static int map_spare(void) {
    app_assets();
    struct res more = sys(SYS_DERIVE, SPARE, R | W, FONT_PAGES, FS_BUF_OFFSET - FONT_PAGES, 0);
    struct res buf = sys(SYS_DERIVE, SPARE, R | W, FS_BUF_OFFSET, FS_BUF_PAGES, 0);
    S.fs.cap = buf.status == OK ? buf.x[1] + 1 : 0;
    S.net.cap = 0;
    return more.status == OK && sys2(SYS_MAP, more.x[1], MORE_HEAP).status == OK;
}

static int new_object(u64 kind, u64 v) {
    struct res r = ask(kind, v, 0, 0);
    return r.x[1] == P_OK ? (int)r.x[2] + 1 : 0;
}

/* With no room for one more, it waits a second: a pipeline's first programs are often done by then. */
#define FORK_TRIES 20
static long do_fork(void) {
    int tries = 0;
    if (S.brk > LARGE_END) return -ENOMEM;      /* a copy has the large run, not the spare one */
    if (!S.child && !S.out) {                   /* the first child: its terminal */
        S.out = new_object(P_PIPE, 0);
        S.keys = new_object(P_PIPE, 0);
        S.modes = new_object(P_VALUE, modes_of(&S.tio));
        S.front = new_object(P_VALUE, S.front_group);
        if (!S.out || !S.keys || !S.modes || !S.front) return -EAGAIN;
    }
    for (int k = 0; k < NFILES; k++)            /* one place in each open file, for both */
        if (S.f[k].type == T_FILE && !S.f[k].obj && !(S.f[k].obj = new_object(P_VALUE, S.f[k].off))) return -EAGAIN;
    extern char __more_size[];                  /* the second code run's, from posix.ld */
again:                                          /* the server makes one copy at a time */
    if (sys(SYS_CALL, PROC_ENDPOINT, P_LEND, 0, FIRST_IMAGE, 0 + 1).x[1] != P_OK) return -EAGAIN;
    if (sys(SYS_CALL, PROC_ENDPOINT, P_LEND, 1, (u64)__more_size, 7 + 1).x[1] != P_OK) { sleep_ms(10); goto again; }
    u64 pid = __leanos_fork_here();
    if (pid) {
        map_spare();
        S.child = 1;
        S.open = 0;
        S.ilen = 0;
        S.pid = (long)pid;
        S.children = S.ended = 0;
        S.pending = 0;
        if (ignored()) ask(P_IGNORE, ignored(), 0, 0);
        S.conn = 0;                             /* the network stays with the parent */
        return 0;
    }
    struct res r = sys(SYS_CALL, PROC_ENDPOINT, P_FORK, FIRST_IMAGE + (u64)__more_size, (S.brk + 4095 - PAGE(2048)) / 4096, LARGE + 1);
    if (r.status == OK && r.x[1] == P_AGAIN) { sleep_ms(10); goto again; }
    if (r.status == OK && r.x[1] == P_FULL && tries++ < FORK_TRIES && !heard()) {
        for (int i = 0; i < 5; i++) if (S.out && !S.child) serve_children(); else sleep_ms(10);
        goto again;
    }
    if (r.status != OK || r.x[1] != P_OK) return -EAGAIN;
    S.children++;
    return (long)r.x[2];
}

/* What exec passes on, after struct proc_exec's head: this program's files and folder, then
   the counts, then the strings. */
struct passed {
    struct file f[NFILES];
    unsigned char fd[NFDS];
    char own[FS_PATH_MAX + 1], cwd[FS_PATH_MAX + 1];
    int out, keys, modes, front, argc, envc;
    u64 ignored;
    char text[];
};

__attribute__((noreturn)) static void done(long code);
static long do_wait(long pid, int *status, long how);
static long do_exec(const char *name, char *const *argv, char *const *envp) {
    char path[FS_PATH_MAX + 1];
    u64 size, kind;
    if (!name_of(name, path)) return -ENAMETOOLONG;
    if (!S.child) {                             /* the first program keeps the window: a copy goes on */
        long pid = do_fork();
        int status = 0;
        if (pid < 0) return pid;
        if (pid) { do_wait(pid, &status, 0); done(WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status)); }
    }
    long e = stat_of(path, &size, &kind);
    if (e) return e;
    if (kind != FS_FILE) return -EACCES;
    if (fs_read_at(&S.fs, path, 0, 0) < 4 || memcmp(fs_data(&S.fs), "\177ELF", 4)) return -ENOEXEC;     /* a shell reads it as a script then */
    struct proc_exec *x = (struct proc_exec *)S.fs.buf;
    struct passed *p = (struct passed *)x->rest;
    memset(x, 0, sizeof *x + sizeof *p);
    strcpy(x->path, path);
    memcpy(p->f, S.f, sizeof S.f);
    memcpy(p->fd, S.fd, sizeof S.fd);
    for (int fd = 0; fd < NFDS; fd++) {
        if (!(S.closing >> fd & 1) || !p->fd[fd]) continue;
        struct file *f = &p->f[p->fd[fd] - 1];
        p->fd[fd] = 0;
        if (--f->refs) continue;
        if (f->obj) {
            unsigned bit = 1u << (f->obj - 1);
            if (f->type != T_PIPE || (f->flags & O_ACCMODE) == O_RDONLY) x->close_read |= bit;
            if (f->type != T_PIPE || (f->flags & O_ACCMODE) == O_WRONLY) x->close_write |= bit;
        }
        *f = (struct file){0};
    }
    strcpy(p->own, S.own);
    strcpy(p->cwd, S.cwd);
    p->out = S.out, p->keys = S.keys, p->modes = S.modes, p->front = S.front;
    p->ignored = ignored();
    u64 at = 0, room = PROC_CHUNK - sizeof *x - sizeof *p;
    for (int list = 0; list < 2; list++)
        for (char *const *a = list ? envp : argv; a && *a; a++) {
            u64 n = strlen(*a) + 1;
            if (n > room - at) return -E2BIG;
            memcpy(p->text + at, *a, n);
            at += n;
            if (list) p->envc++; else p->argc++;
        }
    if (p->argc + p->envc > NSTRINGS) return -E2BIG;
    u64 st = ask(P_EXEC, 0, 0, 1).x[1];         /* no answer if it went well */
    return st == P_NOT_FOUND ? -ENOENT : st == P_NOT_PROGRAM ? -ENOEXEC : -EIO;
}

static long do_wait(long pid, int *status, long how) {
    for (;;) {
        int here = !S.child;                    /* the first program serves the terminal while it waits */
        struct res r = ask(P_WAIT, pid > 0 ? (u64)pid : 0, here || (how & WNOHANG), 0);
        if (r.x[1] != P_OK) return -ECHILD;
        if (r.x[2]) {
            S.children--;
            if (S.ended) S.ended--;
            pump();
            if (status) *status = (int)r.x[3];
            return (long)r.x[2];
        }
        if (how & WNOHANG) { pump(); return 0; }
        serve_children();
        if (heard()) return -EINTR;
    }
}

static long do_kill(long pid, long sig) {
    if (sig < 0 || sig > 64) return -EINVAL;
    int fatal = sig && ends_it(sig);
    if (pid == S.pid) { raise_here((int)sig); return 0; }
    if (pid <= 0 && pid != -1) {                /* a group */
        u64 own = S.child ? ask(P_GROUP, 0, 0, 0).x[2] : 1, g = pid ? (u64)-pid : own;
        if (g == own) raise_here((int)sig);
        long r = (long)ask(P_KILL, PROC_GROUP | g, fatal ? (u64)sig : 0, 0).x[1];
        return r == P_OK || g == own ? 0 : -ESRCH;
    }
    return ask(P_KILL, pid > 0 ? (u64)pid : 0, fatal ? (u64)sig : 0, 0).x[1] == P_OK ? 0 : -ESRCH;
}

static long do_pipe(int *fd, long flags) {
    int a = free_file(), b = a + 1;
    while (b < NFILES && S.f[b].type) b++;
    if (a < 0 || b >= NFILES) return -EMFILE;
    int obj = new_object(P_PIPE, 0);
    if (!obj) return -ENFILE;
    S.f[a] = (struct file){.type = T_PIPE, .flags = O_RDONLY | (int)(flags & O_NONBLOCK), .obj = obj};
    S.f[b] = (struct file){.type = T_PIPE, .flags = O_WRONLY | (int)(flags & O_NONBLOCK), .obj = obj};
    long r = fd_for(a, 0), w = r < 0 ? r : fd_for(b, 0);
    if (w < 0) {
        if (r >= 0) S.fd[r] = 0;
        S.f[a] = S.f[b] = (struct file){0};
        ask(P_CLOSE, (u64)obj - 1, 3, 0);
        return w;
    }
    if (flags & O_CLOEXEC) S.closing |= 1u << r | 1u << w;
    fd[0] = (int)r, fd[1] = (int)w;
    return 0;
}

/* musl's own of these two make the system call themselves, and share the parent's memory. */
int __clone(int (*fn)(void *), void *stack, int flags, void *arg, ...) {
    (void)stack; (void)flags;
    long r = do_fork();
    if (r == 0) _exit(fn(arg));
    return (int)r;
}
pid_t vfork(void) { return fork(); }
pid_t wait3(int *status, int how, struct rusage *use) { if (use) memset(use, 0, sizeof *use); return waitpid(-1, status, how); }

/* The program is done. One that only printed leaves its window up until a key. */
__attribute__((noreturn)) static void done(long code) {
    struct line l = {.n = 0};
    put_dec(&l, (u64)(code & 255));
    l.b[l.n] = 0;
    say("exit ", l.b);
    if (S.child) end_process((int)(code & 255) << 8);
    if (S.out) pump();                          /* what the last of them printed */
    if (S.open && (!S.raw_used || code) && !__leanos_shell) {
        S.tio.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
        S.tio.c_oflag |= OPOST;
        S.ilen = 0;
        static const char end[] = "\n\x1b[90m[done: press a key]\x1b[0m";
        tty_write((const unsigned char *)end, sizeof end - 1);
        wait_input(-1);
    }
    exit_task();
    for (;;) {}
}

/* The time zone chosen in Settings, as TZ says one: "<+0530>-5:30". musl looks at TZ whenever it
   works out a local time, so a zone chosen while the program runs shows within a second. */
static void set_zone(void) {
    if (S.tz[0] && millis() < S.tz_at + 1000) return;
    S.tz_at = millis();
    long z = app_zone();
    u64 a = (u64)(z < 0 ? -z : z);
    struct line l = {.n = 0};
    put_s(&l, z < 0 ? "TZ=<-" : "TZ=<+");
    put_two(&l, a / 60);
    put_two(&l, a % 60);
    put_s(&l, z < 0 ? ">" : ">-");
    put_dec(&l, a / 60);
    put_s(&l, ":");
    put_two(&l, a % 60);
    l.b[l.n] = 0;
    strcpy(S.tz, z ? l.b : "TZ=UTC0");
}

static long answer_to(long n, long a, long b, long c, long d, long e);
long __leanos_syscall(long n, long a, long b, long c, long d, long e, long f) {
    (void)f;
    for (;;) {
        long r = answer_to(n, a, b, c, d, e);
        if (n == SYS_read || n == SYS_wait4) notice_children();
        if (!(S.pending & ~S.mask)) return r;
        int go_on = deliver();
        /* dash holds SIGINT back while it reads and, interrupted, reads again: the next line would be
           lost to it. An empty line lets it go on to its prompt. */
        if (__leanos_shell && n == SYS_read && r == -EINTR && !go_on && c > 0) { *(char *)b = '\n'; return 1; }
        if (!(go_on && r == -EINTR && (n == SYS_read || n == SYS_wait4 || n == SYS_write))) return r;
    }
}

static long answer_to(long n, long a, long b, long c, long d, long e) {
    switch (n) {
    case SYS_read: return do_read(a, (char *)b, (u64)c);
    case SYS_write: return do_write(a, (const char *)b, (u64)c);
    case SYS_readv: case SYS_writev: {
        const struct iovec *v = (const struct iovec *)b;
        long done = 0;
        for (long i = 0; i < c; i++) {
            if (!v[i].iov_len) continue;
            long k = n == SYS_readv ? do_read(a, v[i].iov_base, v[i].iov_len) : do_write(a, v[i].iov_base, v[i].iov_len);
            if (k < 0) return done ? done : k;
            done += k;
            if ((u64)k < v[i].iov_len || (n == SYS_readv && a < 3)) break;
        }
        return done;
    }
    case SYS_openat: return do_open(a, (const char *)b, c);
    case SYS_close: return do_close(a);
    case SYS_dup: return file_of(a) ? fd_for(S.fd[a] - 1, 0) : -EBADF;
    case SYS_pipe2: return do_pipe((int *)a, b);
    case SYS_clone: return (a & 0x100 /* CLONE_VM */) && !(a & 0x4000 /* CLONE_VFORK */) ? -ENOSYS : do_fork();
    case SYS_execve: return do_exec((const char *)a, (char *const *)b, (char *const *)c);
    case SYS_wait4: return do_wait(a, (int *)b, c);
    case SYS_kill: return do_kill(a, b);
    case SYS_tkill: return do_kill(S.pid, b);
    case SYS_tgkill: return do_kill(S.pid, c);
    case SYS_dup3:
        if (!file_of(a) || b < 0 || b >= NFDS) return -EBADF;
        if (a == b) return -EINVAL;
        if (file_of(b)) do_close(b);
        if (c & O_CLOEXEC) S.closing |= 1u << b;
        return fd_for(S.fd[a] - 1, b);
    case SYS_getdents64: return do_getdents(a, (char *)b, (u64)c);
    case SYS_chdir: {
        char path[FS_PATH_MAX + 1];
        u64 size, kind = FS_DIR;
        if (!name_of((const char *)a, path)) return -ENAMETOOLONG;
        long r = path[0] ? stat_of(path, &size, &kind) : 0;
        if (r || kind != FS_DIR) return r ? r : -ENOTDIR;
        strcpy(S.cwd, path);
        return 0;
    }
    case SYS_lseek: {
        struct file *q = file_of(a);
        if (!q) return -EBADF;
        if (q->type == T_TTY || q->type == T_SOCK || q->type == T_PIPE) return -ESPIPE;
        if (q->type == T_NULL || q->type == T_LOG) return 0;
        if (q->type == T_DIR) { if (c != SEEK_SET || b < 0) return -EINVAL; q->off = (u64)b; return b; }
        u64 size = 0, kind;
        if (c == SEEK_END) { long r = stat_of(q->path, &size, &kind); if (r) return r; }
        long to = b + (c == SEEK_CUR ? (long)*place(q) : c == SEEK_END ? (long)size : 0);
        if (to < 0) return -EINVAL;
        q->off = (u64)to;
        moved(q);
        return to;
    }
    case SYS_ftruncate: return b < 0 ? -EINVAL : do_truncate(a, (u64)b);
    case SYS_fsync: case SYS_fdatasync: return 0;       /* the file server's journal has it already */
    case SYS_fstat: {
        struct file *q = file_of(a);
        u64 size = 0, kind = 0;
        if (!q) return -EBADF;
        if (q->type == T_DIR) kind = FS_DIR;
        else if (q->type == T_FILE) { long r = stat_of(q->path, &size, &kind); if (r) return r; }
        fill_stat((struct kstat *)b, size, kind);
        if (q->type == T_DIR || q->type == T_FILE) fill_ino((struct kstat *)b, q->path);
        if (q->type == T_SOCK) ((struct kstat *)b)->st_mode = S_IFSOCK | 0600;
        if (q->type == T_PIPE) ((struct kstat *)b)->st_mode = S_IFIFO | 0600;
        return 0;
    }
    case SYS_newfstatat: {
        const char *name = (const char *)b;
        if (!name[0]) return answer_to(SYS_fstat, a, c, 0, 0, 0);
        char path[FS_PATH_MAX + 1];
        u64 size, kind;
        long r = name_at(a, name, path);
        if (r) return r;
        r = path[0] ? stat_of(path, &size, &kind) : (size = 0, kind = FS_DIR, 0);
        if (!r) fill_stat((struct kstat *)c, size, kind);
        if (!r) fill_ino((struct kstat *)c, path);
        if (!r && !strncmp(path, "bin/", 4)) ((struct kstat *)c)->st_mode |= 0111;
        return r;
    }
    case SYS_faccessat: {
        struct kstat s;
        return answer_to(SYS_newfstatat, a, b, (long)&s, 0, 0);
    }
    case SYS_unlinkat: case SYS_mkdirat: {
        char path[FS_PATH_MAX + 1];
        long r = name_at(a, (const char *)b, path);
        u64 size, kind;
        if (r || n == SYS_mkdirat) return r ? r : err_of(fs_mkdir(&S.fs, path));
        if ((r = stat_of(path, &size, &kind))) return r;
        if ((kind == FS_DIR) != !!(c & AT_REMOVEDIR)) return kind == FS_DIR ? -EISDIR : -ENOTDIR;
        return err_of(fs_delete(&S.fs, path));
    }
    case SYS_renameat: {
        char from[FS_PATH_MAX + 1], to[FS_PATH_MAX + 1];
        long r = name_at(a, (const char *)b, from);
        if (r || (r = name_at(c, (const char *)d, to))) return r;
        return err_of(fs_rename(&S.fs, from, to));
    }
    case SYS_ioctl: return do_ioctl(a, (u64)b, (void *)c);
    case SYS_fcntl: {
        struct file *q = file_of(a);
        if (!q) return -EBADF;
        if (b == F_DUPFD || b == F_DUPFD_CLOEXEC) {
            long fd = fd_for(S.fd[a] - 1, c);
            if (fd >= 0 && b == F_DUPFD_CLOEXEC) S.closing |= 1u << fd;
            return fd;
        }
        if (b == F_GETFD) return S.closing >> a & 1 ? FD_CLOEXEC : 0;
        if (b == F_SETFD) { S.closing = c & FD_CLOEXEC ? S.closing | 1u << a : S.closing & ~(1u << a); return 0; }
        if (b == F_GETFL) return q->flags;
        if (b == F_SETFL) q->flags = (q->flags & O_ACCMODE) | (int)(c & (O_APPEND | O_NONBLOCK));
        return 0;
    }
    case SYS_pselect6: {                                /* as ppoll */
        fd_set *set[2] = {(fd_set *)b, (fd_set *)c}, *odd = (fd_set *)d;
        struct pollfd p[NFDS];
        int np = 0, hits = 0;
        for (int i = 0; i < a && i < NFDS; i++) {
            int in = set[0] && FD_ISSET(i, set[0]), out = set[1] && FD_ISSET(i, set[1]);
            if (in || out) p[np++] = (struct pollfd){.fd = i, .events = (short)((in ? POLLIN : 0) | (out ? POLLOUT : 0))};
        }
        long r = answer_to(SYS_ppoll, (long)p, np, e, 0, 0);
        if (r < 0) return r;
        for (int k = 0; k < 2; k++) if (set[k]) FD_ZERO(set[k]);
        if (odd) FD_ZERO(odd);
        for (int i = 0; i < np; i++) {
            if (p[i].revents & POLLNVAL) return -EBADF;
            if (set[0] && (p[i].revents & (POLLIN | POLLHUP))) { FD_SET(p[i].fd, set[0]); hits++; }
            if (set[1] && (p[i].revents & POLLOUT)) { FD_SET(p[i].fd, set[1]); hits++; }
        }
        return hits;
    }
    case SYS_socket:
        if (a != AF_INET) return -EAFNOSUPPORT;
        if ((b & 15) != SOCK_STREAM) return -EPROTONOSUPPORT;
        {
            int k = free_file();
            long fd = k < 0 ? -EMFILE : fd_for(k, 0);
            if (fd < 0) return fd;
            S.f[k].type = T_SOCK;
            S.f[k].flags = O_RDWR | (int)(b & O_NONBLOCK);
            S.f[k].path[0] = 0;
            return fd;
        }
    case SYS_connect: return do_connect(a, (const struct sockaddr_in *)b, (u64)c);
    case SYS_sendto: return sock_of(a) ? sock_write(sock_of(a), (const char *)b, (u64)c) : -ENOTSOCK;
    case SYS_recvfrom: return sock_of(a) ? sock_read(sock_of(a), (char *)b, (u64)c, d) : -ENOTSOCK;
    case SYS_shutdown: return sock_of(a) ? 0 : -ENOTSOCK;       /* closing is all the service has */
    case SYS_setsockopt: return sock_of(a) ? 0 : -ENOTSOCK;
    case SYS_getsockopt:
        if (!sock_of(a)) return -ENOTSOCK;
        if (b != SOL_SOCKET || c != SO_ERROR) return -ENOPROTOOPT;
        *(int *)d = S.conn_end == 2 ? ECONNRESET : 0;
        return 0;
    case SYS_getpeername: {
        struct file *q = sock_of(a);
        if (!q) return -ENOTSOCK;
        if (!q->path[0]) return -ENOTCONN;
        struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons((unsigned short)q->off),
                                 .sin_addr.s_addr = htonl((unsigned)(q->off >> 16))};
        socklen_t *len = (socklen_t *)c;
        memcpy((void *)b, &sa, *len < sizeof sa ? *len : sizeof sa);
        *len = sizeof sa;
        return 0;
    }
    case SYS_uname: {
        struct utsname *u = (struct utsname *)a;
        memset(u, 0, sizeof *u);
        strcpy(u->sysname, "leanos");
        strcpy(u->nodename, "leanos");
        strcpy(u->release, "1");
        strcpy(u->version, "1");
        strcpy(u->machine, "aarch64");
        return 0;
    }
    case SYS_statfs: case SYS_fstatfs: {
        struct fs_space sp;
        long r = err_of(fs_space(&S.fs, &sp));
        if (r) return r;
        *(struct statfs *)b = (struct statfs){.f_bsize = sp.cluster, .f_frsize = sp.cluster, .f_blocks = sp.clusters, .f_bfree = sp.free,
            .f_bavail = sp.free, .f_files = sp.names, .f_ffree = sp.names - sp.files - sp.folders, .f_namelen = FS_NAME_MAX};
        return 0;
    }
    case SYS_umask: return 022;
    case SYS_fchmod: case SYS_flock: return 0;           /* files have none of these */
    case SYS_utimensat: case SYS_fchmodat: case SYS_fchownat: {     /* nor these, but there must be one */
        struct kstat st;
        return b ? answer_to(SYS_newfstatat, a, b, (long)&st, 0, 0) : 0;
    }
    case SYS_ppoll: {
        struct pollfd *p = (struct pollfd *)a;
        const struct timespec *t = (const struct timespec *)c;
        long ms = t ? t->tv_sec * 1000 + t->tv_nsec / 1000000 : -1;
        u64 end = millis() + (u64)(ms < 0 ? 0 : ms);
        for (;;) {
            int hits = 0, tty = -1, net = 0, pipes = 0;
            for (long i = 0; i < b; i++) {
                p[i].revents = 0;
                if (p[i].fd < 0) continue;
                struct file *q = file_of(p[i].fd);
                if (!q) p[i].revents = POLLNVAL;
                else if (q->type == T_TTY) {
                    if (p[i].events & POLLIN) tty = (int)i;
                    p[i].revents = p[i].events & POLLOUT;
                } else if (q->type == T_SOCK) {
                    net = 1;
                    p[i].revents = p[i].events & POLLOUT;
                    if (net_fill()) p[i].revents |= (p[i].events & POLLIN) | (S.conn_end ? POLLHUP : 0);
                } else if (q->type == T_PIPE) {
                    struct res r = ask(P_STATE, (u64)q->obj - 1, 0, 0);
                    int writes = (q->flags & O_ACCMODE) == O_WRONLY;
                    pipes = 1;
                    if (writes) p[i].revents = (short)((r.x[2] < PROC_CHUNK ? p[i].events & POLLOUT : 0) | (r.x[3] & STATE_NO_READER ? POLLERR : 0));
                    else p[i].revents = (short)((r.x[2] ? p[i].events & POLLIN : 0) | (r.x[3] & STATE_NO_WRITER ? POLLHUP : 0));
                } else p[i].revents = p[i].events & (POLLIN | POLLOUT);
                hits += p[i].revents != 0;
            }
            long left = ms < 0 ? -1 : end > millis() ? (long)(end - millis()) : 0;
            if (tty >= 0 && wait_input(hits ? 0 : net || pipes ? (left < 0 || left > 10 ? 10 : left) : left)) {
                if (ctrl_c()) { if (heard()) return -EINTR; continue; }
                hits += !p[tty].revents;
                p[tty].revents |= POLLIN;
            }
            if (heard()) return -EINTR;
            if (hits || left == 0 || (tty >= 0 && !net && !pipes)) return hits;
            if (pipes) serve_children();
            if (tty < 0) breathe(net && (left < 0 || left > 1) ? 1 : left < 0 || left > 50 ? 50 : (u64)left);
        }
    }
    case SYS_getcwd:
        if ((u64)b < strlen(S.cwd) + 2) return -ERANGE;
        ((char *)a)[0] = '/';
        memcpy((char *)a + 1, S.cwd, strlen(S.cwd) + 1);
        return (long)strlen(S.cwd) + 2;
    case SYS_brk:
        if ((u64)a >= S.brk0 && (u64)a <= HEAP_END) S.brk = (u64)a;
        return (long)S.brk;
    case SYS_clock_gettime: {
        struct timespec *t = (struct timespec *)b;
        u64 us = ticks_scaled(1000000);
        *t = (struct timespec){.tv_sec = (time_t)(us / 1000000), .tv_nsec = (long)(us % 1000000 * 1000)};
        if (a == CLOCK_REALTIME) {
            u64 wall = sys0(SYS_TIME).x[6];             /* 0 until a time server has said */
            if (wall) *t = (struct timespec){.tv_sec = (time_t)wall};
            set_zone();
        }
        return 0;
    }
    case SYS_nanosleep: case SYS_clock_nanosleep: {
        const struct timespec *t = (const struct timespec *)(n == SYS_nanosleep ? a : c);
        if (n == SYS_clock_nanosleep && b) return -EINVAL;
        u64 end = millis() + (u64)t->tv_sec * 1000 + (u64)(t->tv_nsec + 999999) / 1000000;
        while (millis() < end) {                        /* and hear the window's close button */
            u64 left = end - millis();
            if (S.out && !S.child) pump();
            breathe(left > 50 ? 50 : left);
            ctrl_c();
            if (heard()) return -EINTR;
        }
        return 0;
    }
    case SYS_getrandom: {
        for (long i = 0; i < b;) {
            struct res r = sys0(SYS_RANDOM);
            if (r.status != OK) return i ? i : -EIO;
            for (int k = 0; k < 40 && i < b; k++) ((char *)a)[i++] = ((char *)&r.x[1])[k];
        }
        return b;
    }
    case SYS_exit: case SYS_exit_group: done(a);
    case SYS_set_tid_address: case SYS_getpid: case SYS_gettid: return S.pid;
    case SYS_getsid: return 1;
    case SYS_getpgid: case SYS_setpgid: {
        int own = a == 0 || a == S.pid;
        if (!S.child && own) return n == SYS_getpgid ? 1 : b == 0 || b == 1 ? 0 : -EPERM;
        struct res r = ask(P_GROUP, own ? 0 : (u64)a, n == SYS_getpgid ? 0 : (u64)(b ? b : a ? a : S.pid) + 1, 0);
        return r.x[1] != P_OK ? -ESRCH : n == SYS_getpgid ? (long)r.x[2] : 0;
    }
    case SYS_getppid: return S.child ? 1 : 0;
    case SYS_setsid: return 0;
    case SYS_getuid: case SYS_geteuid: case SYS_getgid: case SYS_getegid: return 0;
    case SYS_rt_sigaction: {
        static const struct action none;
        if (a < 1 || a > 64) return -EINVAL;
        if (c) *(struct action *)c = a <= NSIGNALS ? S.act[a] : none;
        if (!b || a > NSIGNALS) return 0;
        if (a == SIGKILL || a == SIGSTOP) return -EINVAL;
        u64 before = ignored();
        S.act[a] = *(const struct action *)b;
        if (S.child && ignored() != before) ask(P_IGNORE, ignored(), 0, 0);
        return 0;
    }
    case SYS_rt_sigprocmask: {
        u64 before = S.mask, set = b ? *(const u64 *)b : 0;
        if (b) S.mask = a == SIG_BLOCK ? before | set : a == SIG_UNBLOCK ? before & ~set : set;
        S.mask &= ~(BIT(SIGKILL) | BIT(SIGSTOP));
        if (c) *(u64 *)c = before;
        return 0;
    }
    case SYS_rt_sigpending: *(u64 *)a = S.pending; return 0;
    case SYS_rt_sigsuspend: {
        u64 before = S.mask;
        S.mask = *(const u64 *)a;
        while (!heard()) {
            if (S.child || !S.out) breathe(10); else serve_children();
            ctrl_c();
            notice_children();
        }
        deliver();
        S.mask = before;
        return -EINTR;
    }
    case SYS_futex: case SYS_munmap: case SYS_madvise: return 0;
    case SYS_mmap: return -ENOMEM;
    /* leanos's own, for run and stop (user/posix/bin): a program by itself, from struct proc_run at a;
       and an end to what runs in slot a. The slot, or minus the server's answer, P_... */
    case 5000: {                                /* start a program: struct proc_run (user/proc.h) */
        const struct proc_run *run = (const void *)a;
        const char *name = run->path;
        for (const char *p = name; *p; p++) if (*p == '/') name = p + 1;
        /* one copy is enough; asked either way, so that the display has let go of a slot's last run */
        if (app_raise(run->files ? "" : name)) { say(name, " is already open"); return 0; }
        memcpy(S.fs.buf, (const void *)a, PROC_CHUNK);
        struct res r = ask(P_RUN, 0, 0, 1);
        return r.x[1] == P_OK ? (long)r.x[2] : -(long)r.x[1];
    }
    case 5001: return -(long)ask(P_STOP, (u64)a, 0, 0).x[1];
    case 5002: {                                /* one request of the network service: struct net_ask */
        struct { u64 op, arg, x2, x3; const char *text; char *data; u64 room; } *n = (void *)a;
        struct res r = net_call(&S.net, n->op, n->arg, n->text);
        n->x2 = r.x[2], n->x3 = r.x[3];
        if (n->data) memcpy(n->data, net_data(&S.net), n->room < NET_CHUNK ? n->room : NET_CHUNK);
        return (long)r.x[1];
    }
    case 5003: say((const char *)a, ""); return 0;      /* a line in the serial log */
    default: return -ENOSYS;
    }
}

/* There are no users or groups, and few limits. */
/* The one user there is: whoever has the keyboard. */
struct passwd *getpwuid(uid_t u) {
    static struct passwd one = {.pw_name = "root", .pw_passwd = "x", .pw_gecos = "", .pw_shell = "/bin/sh"};
    one.pw_dir = getenv("HOME");
    if (!one.pw_dir) one.pw_dir = "/";
    return u ? 0 : &one;
}
struct passwd *getpwnam(const char *n) { return strcmp(n, "root") ? 0 : getpwuid(0); }
struct group *getgrgid(gid_t g) { (void)g; return 0; }
struct group *getgrnam(const char *n) { (void)n; return 0; }
long sysconf(int what) {
    switch (what) {
    case _SC_ARG_MAX: return 8192;
    case _SC_CHILD_MAX: return 3;
    case _SC_OPEN_MAX: return NFDS;
    case _SC_CLK_TCK: return 100;
    case _SC_PAGESIZE: return 4096;
    case _SC_NPROCESSORS_CONF: case _SC_NPROCESSORS_ONLN: return 4;
    default: return -1;
    }
}

/* musl's is among the Linux-only calls, which are not here (tools/mkmusl.sh). */
ssize_t getrandom(void *b, size_t n, unsigned flags) {
    long r = __leanos_syscall(SYS_getrandom, (long)b, (long)n, flags, 0, 0, 0);
    if (r >= 0) return r;
    errno = (int)-r;
    return -1;
}

/* ---- the start ---- */

int main();
int __libc_start_main(int (*)(), int, char **, void (*)(void), void (*)(void), void (*)(void));
extern char __data_load[], __data_start[], __data_end[];

/* What a port may set: the file its program opens when it was given none, from its folder,
   and options it always starts with, before its files (ended by 0). */
__attribute__((weak)) const char *const __leanos_default_file = 0;
__attribute__((weak)) const char *const *const __leanos_options = 0;
/* More of its environment (ended by 0); and whether its window goes when it ends, whatever it printed. */
__attribute__((weak)) const char *const *const __leanos_environment = 0;
__attribute__((weak)) const int __leanos_shell = 0;

/* Started by another program's exec: its files, its folder, and the arguments it gave. */
__attribute__((noreturn)) static void begin_exec(void) {
    static char keep[PROC_CHUNK];
    static u64 args[NSTRINGS + 7];
    ask(P_ARGS, 0, 0, 1);
    memcpy(keep, S.fs.buf, sizeof keep);
    struct passed *p = (struct passed *)((struct proc_exec *)keep)->rest;
    memcpy(S.f, p->f, sizeof S.f);
    memcpy(S.fd, p->fd, sizeof S.fd);
    strcpy(S.own, p->own);
    strcpy(S.cwd, p->cwd);
    S.child = 1;
    S.out = p->out, S.keys = p->keys, S.modes = p->modes, S.front = p->front;
    for (int s = 1; s <= NSIGNALS; s++) if (p->ignored >> (s - 1) & 1) S.act[s].fn = SIG_IGN;
    char *t = p->text;
    int k = 0;
    for (int i = 0; i < p->argc; i++, t += strlen(t) + 1) args[k++] = (u64)t;
    args[k++] = 0;
    set_zone();             /* the zone leanos gave the first program may have changed in Settings since */
    for (int i = 0; i < p->envc; i++, t += strlen(t) + 1)
        args[k++] = (u64)(!strcmp(t, "TZ=UTC0") || !strncmp(t, "TZ=<", 4) ? S.tz : t);
    args[k++] = 0;
    static u64 seed[2];
    struct res r = sys0(SYS_RANDOM);
    seed[0] = r.x[1], seed[1] = r.x[2];
    args[k++] = AT_PAGESZ, args[k++] = 4096;
    args[k++] = AT_RANDOM, args[k++] = (u64)seed;
    __libc_start_main(main, p->argc, (char **)args, 0, 0, 0);
    for (;;) {}
}

__attribute__((noreturn, used)) static void begin(u64 how, u64 pid) {
    memset(__bss_start, 0, (size_t)(__bss_end - __bss_start));
    memcpy(__data_start, __data_load, (size_t)(__data_end - __data_start));
    S.mono = font_of(app_assets(), 9);
    fs_init(&S.fs, SPARE_PAGE);
    net_init_open(&S.net, SPARE_PAGE);
    if (!map_spare()) { say("no heap", ""); exit_task(); }
    S.pid = pid ? (long)pid : 1;
    S.front_group = 1;
    S.brk0 = S.brk = HEAP;
    S.f[0] = (struct file){.type = T_TTY, .refs = 3, .flags = O_RDWR};
    S.fd[0] = S.fd[1] = S.fd[2] = 1;
    /* a terminal's usual keys and habits: ssh tells the other computer's terminal to have them too */
    S.tio = (struct termios){.c_iflag = ICRNL | IUTF8, .c_oflag = OPOST | ONLCR, .c_cflag = CS8 | CREAD | B38400,
        .c_lflag = ICANON | ECHO | ISIG | IEXTEN | ECHOE | ECHOK | ECHOCTL | ECHOKE,
        .c_cc = {[VINTR] = 3, [VQUIT] = 28, [VERASE] = 127, [VKILL] = 21, [VEOF] = 4, [VSTART] = 17, [VSTOP] = 19,
                 [VSUSP] = 26, [VREPRINT] = 18, [VWERASE] = 23, [VLNEXT] = 22, [VDISCARD] = 15}};
    S.tio.c_cc[VMIN] = 1;

    if (how == START_EXEC) begin_exec();
    static char names[NARGS][FS_PATH_MAX + 2];
    static u64 args[NARGS + NOPTS + 18];                /* argv, 0, environment, 0, the auxiliary vector */
    int argc = 1, files, whole = 0;
    const char *argv[NARGS + NOPTS];
    if (__leanos_options) while (argc <= NOPTS && __leanos_options[argc - 1]) { argv[argc] = __leanos_options[argc - 1]; argc++; }
    files = argc;
    long n = fs_grants(&S.fs);
    const char *d = fs_data(&S.fs);
    for (long i = 0; i < n; i++) {
        const char *path = ++d;                 /* after its rights */
        if (i == 0 && !strncmp(path, "apps/", 5)) strcpy(S.own, path);
        else if (!path[0]) whole = 1;           /* the shell's: every file */
        else if (argc - files < NARGS - 1) {
            char *to = names[argc - files + 1];
            to[0] = '/';
            strcpy(to + 1, path);
            argv[argc++] = to;
        }
        d += strlen(d) + 1;
    }
    if (argc == files && __leanos_default_file) argv[argc++] = __leanos_default_file;
    if (!whole) strcpy(S.cwd, S.own);
    strcpy(names[0], S.own[0] ? S.own + 5 : "program");
    argv[0] = names[0];
    int k = 0;
    for (; k < argc; k++) args[k] = (u64)argv[k];
    set_zone();
    args[++k] = (u64)"TERM=leanos";             /* user/posix/leanos.ti */
    static char home[8 + FS_PATH_MAX] = "HOME=/", tmp[8 + FS_PATH_MAX + 1] = "TMPDIR=/";
    args[++k] = (u64)strcat(home, S.own);       /* the one folder it may write in */
    args[++k] = (u64)strcat(tmp, S.own);
    args[++k] = (u64)S.tz;
    args[++k] = (u64)(whole ? "PATH=/bin:/" : "PATH=/bin");
    for (const char *const *e = __leanos_environment; e && *e && k < NARGS + NOPTS + 8; e++) args[++k] = (u64)*e;
    ++k;
    static u64 seed[2];
    struct res r = sys0(SYS_RANDOM);
    seed[0] = r.x[1], seed[1] = r.x[2];
    args[++k] = AT_PAGESZ, args[++k] = 4096;
    args[++k] = AT_RANDOM, args[++k] = (u64)seed;
    __libc_start_main(main, argc, (char **)args, 0, 0, 0);
    for (;;) {}
}

/* The first page of the first code run. It maps the second (capability 7), where all the rest
   is, at page 1024, and the large run at page 2048, and moves to the bigger stack. */
_Static_assert(SYS_MAP == 2, "the call below");
__attribute__((section(".text.start"), naked, noreturn)) void _start(void) {
    __asm__("mov x8, #2\n mov x0, #7\n mov x1, #1024\n svc #0\n"
            "mov x8, #2\n mov x0, #8\n mov x1, #2048\n svc #0\n"
            "mov x9, #0x80840000\n mov sp, x9\n"
            /* START, lending the large run: after a fork it is the parent's memory from here on */
            "mov x8, #10\n mov x0, #9\n mov x1, #1\n mov x2, #0\n mov x3, #0\n mov x4, #9\n svc #0\n"
            "cbnz x0, 1f\n cmp x1, #1\n b.ne 2f\n b %1\n1: mov x1, #0\n2: mov x0, x1\n mov x1, x2\n"
            "mov x29, #0\n mov x30, #0\n b %0" :: "S"(begin), "S"(__leanos_fork_child));
}
