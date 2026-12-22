/* What a C program written for Unix finds under musl on leanos: this file answers the system
   calls musl would make to Linux, with a program's own memory, its window, and the files it
   was given. It is part of the program, in its memory, with its capabilities: it grants
   nothing, and what it gets wrong it gets wrong for that program alone.

   Memory: code and constants in the code run; .data and .bss in the data pages, .data copied
   there from the code run at the start; the heap (brk) at the start of the spare run, up to
   the window's pixels; the file server's buffer in its last pages.

   Input and output 0, 1 and 2 are a terminal, drawn in the program's window: the escape
   sequences of a VT100 that editors and shells use, in 16 colors. The window opens with the
   first output or input. Names of files: "/x" is x at the top of the card; "x" is in the
   program's own folder, apps/NAME. argv is the program's name, then the files it was given
   (run NAME FILE...), each from the top. Which files it may touch is the file server's to
   say, not this file's.

   There are no threads, processes or signals; what is missing answers ENOSYS. */
#define memset leanos_memset            /* lib.h's own copies, beside musl's */
#define memcpy leanos_memcpy
#include "../app.h"
#include "../fs.h"
#undef memset
#undef memcpy
#include <errno.h>
#include <fcntl.h>
#include <elf.h>
#include <limits.h>
#include <poll.h>
#include <stddef.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <termios.h>
#include <time.h>
#include "kstat.h"

#define COLS 60
#define ROWS 18
#define CW 9
#define CH 18
#define PADX 6
#define PADY 5
#define WW (COLS * CW + 2 * PADX)
#define WH (ROWS * CH + 2 * PADY)
#define WIN_PAGES ((WW * WH * 4 + 4095) / 4096)
#define WIN_AT (FS_BUF_OFFSET - WIN_PAGES)      /* pages into the spare run */
/* The large run (capability 8), 2 MiB at page 2048: 256 KiB of stack, with the page below it
   not mapped, so running out of it stops the program; the rest is the heap. */
#define HEAP PAGE(2048 + 64)
#define HEAP_END PAGE(2048 + 512)
#define NFILES 16
#define NARGS 9
#define INPUT 4600                              /* a whole paste, and some keys */

struct cell { unsigned char c, fg, bg, bold; };
struct file { char path[FS_PATH_MAX + 1]; int flags; u64 off; };    /* flags: open's, + 1 (0: closed) */

static struct {
    struct fs_client fs;
    struct surface win;
    struct font mono;
    u64 brk0, brk;
    struct file f[NFILES];                      /* descriptors 3 and up */
    char own[FS_PATH_MAX + 1];                  /* the program's folder */
    /* the terminal */
    int open, dirty, raw_used, printed;
    struct cell cell[ROWS][COLS];
    unsigned touched;                           /* rows to draw, a bit each */
    int x, y, sx, sy, wrap, hide, drawn_y;
    unsigned char fg, bg, bold, inverse;
    int esc, np, p[8], priv;                    /* a sequence being read */
    struct termios tio;
    unsigned char in[INPUT];
    int ihead, ilen, eof;
    int line_len;                               /* a line being typed, at in's end */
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
    for (int x = 0; x < COLS; x++) {
        struct cell *c = &S.cell[y][x];
        unsigned fg = color(c->fg + (c->bold && c->fg < 8 ? 8 : 0)), bg = color(c->bg);
        if (x == S.x && y == S.y && !S.hide) { unsigned t = fg; fg = bg; bg = t; }
        fill(s, PADX + x * CW, top, CW, CH, bg);
        if (c->c > 32) {
            char one[2] = {(char)c->c, 0};
            font_text(s, &S.mono, PADX + x * CW, top + 14, one, fg);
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

static void scroll(void) {
    for (int y = 1; y < ROWS; y++) for (int x = 0; x < COLS; x++) S.cell[y - 1][x] = S.cell[y][x];
    blank(ROWS - 1, 0, COLS);
    S.touched = (1u << ROWS) - 1;
}

static void newline(void) { if (S.y == ROWS - 1) scroll(); else S.y++; }

static void open_window(void) {
    if (S.open) return;
    S.open = 1;
    S.win = app_surface_at(WIN_AT, WW, WH);
    fill(&S.win, 0, 0, WW, WH, color(0));
    S.fg = 7;
    for (int y = 0; y < ROWS; y++) blank(y, 0, COLS);
    draw();
    char title[9] = {0};
    for (int i = 0; i < 8 && S.own[0] && S.own[5 + i]; i++) title[i] = S.own[5 + i];
    if (title[0] >= 'a' && title[0] <= 'z') title[0] -= 32;
    u64 r = app_open_at(WIN_AT, WW, WH, title[0] ? title : "Program");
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

static int clamp(int v, int max) { return v < 0 ? 0 : v > max ? max : v; }

static void csi(int c) {
    int a = S.p[0], n = a ? a : 1, b = S.np > 1 && S.p[1] ? S.p[1] : 1;
    if (S.priv) {
        if (a == 25 && (c == 'h' || c == 'l')) S.hide = c == 'l';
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
    case 'm': for (int i = 0; i < (S.np ? S.np : 1); i++) sgr(S.p[i]); break;
    case 's': S.sx = S.x; S.sy = S.y; break;
    case 'u': S.x = S.sx; S.y = S.sy; break;
    case 'n':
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
        else if (c == '(' || c == ')') S.esc = 3;               /* a character set: its name follows */
        else if (c == '7') S.sx = S.x, S.sy = S.y;
        else if (c == '8') S.x = S.sx, S.y = S.sy;
        return;
    }
    if (S.esc == 3) { S.esc = 0; return; }
    if (S.esc == 2) {
        if (c >= '0' && c <= '9') {
            if (!S.np) S.np = 1;
            int *p = &S.p[S.np - 1];
            if (*p < 10000) *p = *p * 10 + c - '0';
        } else if (c == ';') {
            if (!S.np) S.np = 1;
            if (S.np < 8) S.p[S.np++] = 0;
        } else if (c >= '<' && c <= '?') S.priv = 1;
        else if (c >= '@') { S.esc = 0; csi(c); }
        return;
    }
    if (c == 27) S.esc = 1;
    else if (c == '\n') { S.wrap = 0; newline(); if (S.tio.c_oflag & OPOST) S.x = 0; }
    else if (c == '\r') S.x = 0, S.wrap = 0;
    else if (c == '\b') { if (S.x) S.x--; S.wrap = 0; }
    else if (c == '\t') S.x = clamp((S.x + 8) & ~7, COLS - 1);
    else if (c >= 32 && c != 127 && (c < 128 || c >= 192)) {    /* a byte that starts a character */
        if (S.wrap) { S.x = 0; newline(); S.wrap = 0; }
        S.cell[S.y][S.x] = S.inverse ? (struct cell){c < 128 ? c : '?', S.bg, S.fg, 0}
                                     : (struct cell){c < 128 ? c : '?', S.fg, S.bg, S.bold};
        S.touched |= 1u << S.y;
        if (S.x == COLS - 1) S.wrap = 1;
        else S.x++;
    }
}

static long tty_write(const unsigned char *b, u64 n) {
    open_window();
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
    if (k >= KEY_UP && k <= KEY_PGDN) put_in(seq[k - KEY_UP]);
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
    else if (e.kind == EV_PASTE) {
        char t[17] = {0};
        paste_text(e, t);
        put_in(t);
    }
}

/* Wait for input: for good, or `ms`. Whether there is any. */
static int wait_input(long ms) {
    open_window();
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

static int next_in(void) {
    int c = S.in[S.ihead];
    S.ihead = (S.ihead + 1) % INPUT;
    S.ilen--;
    return c;
}

static long tty_read(unsigned char *b, u64 n) {
    static unsigned char typed[256];            /* a line, in canonical mode */
    static int len, at;
    if (!n) return 0;
    if (!(S.tio.c_lflag & ICANON)) {
        int min = S.tio.c_cc[VMIN], tenths = S.tio.c_cc[VTIME];
        if (!wait_input(min ? -1 : tenths * 100)) return 0;
        u64 k = 0;
        while (k < n && S.ilen) {
            int c = next_in();
            b[k++] = (unsigned char)(c == '\r' && (S.tio.c_iflag & ICRNL) ? '\n' : c);
        }
        return (long)k;
    }
    if (at == len) {
        at = len = 0;
        for (;;) {
            wait_input(-1);
            int c = next_in();
            if (c == 27) {                      /* an arrow, or the like: nothing to do with a line */
                while (S.ilen && (c = next_in()) != 0 && (c == '[' || c < '@')) {}
                continue;
            }
            if (c == '\r') c = '\n';
            if (c == 4) { if (!len) return 0; break; }
            if (c == 127 || c == 8) {
                if (len) { len--; if (S.tio.c_lflag & ECHO) tty_write((const unsigned char *)"\b \b", 3); }
                continue;
            }
            if ((c < 32 && c != '\n' && c != '\t') || len == (int)sizeof typed - 1 + (c == '\n')) continue;
            typed[len++] = (unsigned char)c;
            if (S.tio.c_lflag & ECHO) { unsigned char e = (unsigned char)c; tty_write(&e, 1); }
            if (c == '\n') break;
        }
    }
    u64 k = 0;
    while (k < n && at < len) b[k++] = typed[at++];
    return (long)k;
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
static int name_of(const char *from, char to[FS_PATH_MAX + 1]) {
    int n = 0;
    if (from[0] != '/') {
        for (; S.own[n]; n++) to[n] = S.own[n];
    }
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

static long stat_of(const char *path, u64 *size, u64 *kind) {
    fs_path(&S.fs, path);
    struct res r = fs_call(&S.fs, FS_STAT, 0);
    *size = r.x[2];
    *kind = r.x[3];
    return err_of(r.x[1]);
}

static struct file *file_of(long fd) {
    return fd >= 3 && fd < 3 + NFILES && S.f[fd - 3].flags ? &S.f[fd - 3] : 0;
}

static long do_open(const char *name, long flags) {
    int k = 0;
    while (k < NFILES && S.f[k].flags) k++;
    if (k == NFILES) return -EMFILE;
    struct file *f = &S.f[k];
    if (!name_of(name, f->path)) return -ENAMETOOLONG;
    u64 size, kind;
    long e = stat_of(f->path, &size, &kind);
    if (e == -ENOENT && (flags & O_CREAT)) e = err_of(fs_write(&S.fs, f->path, "", 0));
    else if (e == 0 && (flags & O_CREAT) && (flags & O_EXCL)) return -EEXIST;
    else if (e == 0 && kind == FS_DIR) return -EISDIR;
    else if (e == 0 && (flags & O_TRUNC) && (flags & O_ACCMODE) != O_RDONLY) e = err_of(fs_write(&S.fs, f->path, "", 0));
    if (e) return e;
    f->flags = (int)(flags & (O_ACCMODE | O_APPEND)) + 1;
    f->off = 0;
    return k + 3;
}

static long do_read(long fd, char *b, u64 n) {
    if (fd >= 0 && fd < 3) return tty_read((unsigned char *)b, n);
    struct file *f = file_of(fd);
    if (!f || ((f->flags - 1) & O_ACCMODE) == O_WRONLY) return -EBADF;
    u64 done = 0;
    while (done < n) {
        fs_path(&S.fs, f->path);
        fs_offset(&S.fs, f->off);
        struct res r = fs_call(&S.fs, FS_READ, 0);
        if (r.x[1] != FS_OK) return done ? (long)done : err_of(r.x[1]);
        u64 k = r.x[2] < n - done ? r.x[2] : n - done;
        if (!k) break;
        memcpy(b + done, fs_data(&S.fs), k);
        f->off += k;
        done += k;
    }
    return (long)done;
}

static long do_write(long fd, const char *b, u64 n) {
    if (fd >= 0 && fd < 3) return tty_write((const unsigned char *)b, n);
    struct file *f = file_of(fd);
    if (!f || ((f->flags - 1) & O_ACCMODE) == O_RDONLY) return -EBADF;
    if ((f->flags - 1) & O_APPEND) {
        u64 kind;
        long e = stat_of(f->path, &f->off, &kind);
        if (e) return e;
    }
    for (u64 done = 0; done < n;) {
        u64 k = n - done < FS_CHUNK ? n - done : FS_CHUNK;
        long e = err_of(fs_write_at(&S.fs, f->path, f->off, b + done, k));
        if (e) return done ? (long)done : e;
        f->off += k;
        done += k;
    }
    return (long)n;
}

/* The file server sets a file's whole content or writes into it, and has no request to cut
   one short: what stays is read back first, past the heap's end if it is more than a request. */
static long do_truncate(long fd, u64 len) {
    struct file *f = file_of(fd);
    if (!f || ((f->flags - 1) & O_ACCMODE) == O_RDONLY) return -EINVAL;
    u64 size, kind, at = f->off;
    long e = stat_of(f->path, &size, &kind);
    if (e || len == size) return e;
    char *keep = (char *)S.brk;
    u64 room = HEAP_END - S.brk;
    int access = f->flags;
    if (len < size) {
        if (len > room) { f->flags = access; return -ENOSPC; }
        f->off = 0;
        f->flags = O_RDWR + 1;
        e = do_read(fd, keep, len);
        if (e == (long)len && !(e = err_of(fs_write(&S.fs, f->path, "", 0)))) {
            f->off = 0;
            e = do_write(fd, keep, len);
        }
        e = e == (long)len ? 0 : e < 0 ? e : -EIO;
    } else {
        static const char zeros[256];
        f->flags = O_RDWR + 1;
        for (f->off = size, e = 0; e == 0 && f->off < len;) {
            long k = do_write(fd, zeros, len - f->off < sizeof zeros ? len - f->off : sizeof zeros);
            if (k < 0) e = k;
        }
    }
    f->flags = access;
    f->off = at;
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

static long do_ioctl(long fd, u64 op, void *arg) {
    if (fd < 0 || fd > 2) return file_of(fd) ? -ENOTTY : -EBADF;
    if (op == TIOCGWINSZ) {
        *(struct winsize *)arg = (struct winsize){.ws_row = ROWS, .ws_col = COLS, .ws_xpixel = WW, .ws_ypixel = WH};
        return 0;
    }
    if (op == TCGETS) { memcpy(arg, &S.tio, offsetof(struct termios, c_cc) + 19); return 0; }   /* the kernel's NCCS */
    if (op >= TCSETS && op <= TCSETSF) {
        memcpy(&S.tio, arg, offsetof(struct termios, c_cc) + 19);
        if (!(S.tio.c_lflag & ICANON)) S.raw_used = 1;
        if (op == TCSETSF) S.ilen = 0;
        return 0;
    }
    return -ENOTTY;
}

/* The program is done. One that only printed leaves its window up until a key. */
static void done(long code) {
    struct line l = {.n = 0};
    put_dec(&l, (u64)(code & 255));
    l.b[l.n] = 0;
    say("exit ", l.b);
    if (S.open && (!S.raw_used || code)) {
        S.tio.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
        S.tio.c_oflag |= OPOST;
        S.ilen = 0;
        static const char end[] = "\n\x1b[90m[done: press a key]\x1b[0m";
        tty_write((const unsigned char *)end, sizeof end - 1);
        wait_input(-1);
    }
    exit_task();
}

long __leanos_syscall(long n, long a, long b, long c, long d, long e, long f) {
    (void)e; (void)f;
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
    case SYS_openat: return do_open((const char *)b, c);
    case SYS_close: {
        if (a >= 0 && a < 3) return 0;
        struct file *q = file_of(a);
        if (!q) return -EBADF;
        q->flags = 0;
        return 0;
    }
    case SYS_lseek: {
        struct file *q = file_of(a);
        if (!q) return a >= 0 && a < 3 ? -ESPIPE : -EBADF;
        u64 size = 0, kind;
        if (c == SEEK_END) { long r = stat_of(q->path, &size, &kind); if (r) return r; }
        long to = b + (c == SEEK_CUR ? (long)q->off : c == SEEK_END ? (long)size : 0);
        if (to < 0) return -EINVAL;
        q->off = (u64)to;
        return to;
    }
    case SYS_ftruncate: return b < 0 ? -EINVAL : do_truncate(a, (u64)b);
    case SYS_fsync: case SYS_fdatasync: return 0;       /* the file server's journal has it already */
    case SYS_fstat: {
        struct file *q = file_of(a);
        u64 size = 0, kind = 0;
        if (!q && (a < 0 || a > 2)) return -EBADF;
        if (q) { long r = stat_of(q->path, &size, &kind); if (r) return r; }
        fill_stat((struct kstat *)b, size, kind);
        return 0;
    }
    case SYS_newfstatat: {
        const char *name = (const char *)b;
        if (!name[0]) return __leanos_syscall(SYS_fstat, a, c, 0, 0, 0, 0);
        char path[FS_PATH_MAX + 1];
        u64 size, kind;
        if (!name_of(name, path)) return -ENAMETOOLONG;
        long r = path[0] ? stat_of(path, &size, &kind) : (size = 0, kind = FS_DIR, 0);
        if (!r) fill_stat((struct kstat *)c, size, kind);
        return r;
    }
    case SYS_faccessat: {
        struct kstat s;
        return __leanos_syscall(SYS_newfstatat, a, b, (long)&s, 0, 0, 0);
    }
    case SYS_unlinkat: case SYS_mkdirat: {
        char path[FS_PATH_MAX + 1];
        if (!name_of((const char *)b, path)) return -ENAMETOOLONG;
        return err_of(n == SYS_mkdirat ? fs_mkdir(&S.fs, path) : fs_delete(&S.fs, path));
    }
    case SYS_renameat: {
        char from[FS_PATH_MAX + 1], to[FS_PATH_MAX + 1];
        if (!name_of((const char *)b, from) || !name_of((const char *)d, to)) return -ENAMETOOLONG;
        return err_of(fs_rename(&S.fs, from, to));
    }
    case SYS_ioctl: return do_ioctl(a, (u64)b, (void *)c);
    case SYS_fcntl: return (a >= 0 && a < 3) || file_of(a) ? (b == F_GETFL && file_of(a) ? file_of(a)->flags - 1 : b == F_GETFL ? O_RDWR : b == F_DUPFD || b == F_DUPFD_CLOEXEC ? -EINVAL : 0) : -EBADF;
    case SYS_ppoll: {
        struct pollfd *p = (struct pollfd *)a;
        const struct timespec *t = (const struct timespec *)c;
        long ms = t ? t->tv_sec * 1000 + t->tv_nsec / 1000000 : -1;
        int hits = 0, tty = -1;
        for (long i = 0; i < b; i++) {
            p[i].revents = 0;
            if (p[i].fd < 0) continue;
            if (p[i].fd > 2) p[i].revents = file_of(p[i].fd) ? p[i].events & (POLLIN | POLLOUT) : POLLNVAL;
            else {
                if (p[i].events & POLLIN) tty = (int)i;
                p[i].revents = p[i].events & POLLOUT;
            }
            hits += p[i].revents != 0;
        }
        if (tty >= 0 && wait_input(hits ? 0 : ms)) { hits += !p[tty].revents; p[tty].revents |= POLLIN; }
        return hits;
    }
    case SYS_getcwd:
        if ((u64)b < strlen(S.own) + 2) return -ERANGE;
        ((char *)a)[0] = '/';
        memcpy((char *)a + 1, S.own, strlen(S.own) + 1);
        return (long)strlen(S.own) + 2;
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
        }
        return 0;
    }
    case SYS_nanosleep: case SYS_clock_nanosleep: {
        const struct timespec *t = (const struct timespec *)(n == SYS_nanosleep ? a : c);
        if (n == SYS_clock_nanosleep && b) return -EINVAL;
        u64 end = millis() + (u64)t->tv_sec * 1000 + (u64)(t->tv_nsec + 999999) / 1000000;
        while (millis() < end) {                        /* and hear the window's close button */
            if (S.open) {
                struct event ev = app_poll(S.dirty);
                S.dirty = 0;
                if (ev.kind != EV_NONE) take(ev);
            }
            u64 left = end > millis() ? end - millis() : 0;
            sleep_ms(left > 50 ? 50 : left ? left : 1);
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
    case SYS_set_tid_address: case SYS_getpid: case SYS_gettid: return 1;
    case SYS_getuid: case SYS_geteuid: case SYS_getgid: case SYS_getegid: return 0;
    case SYS_rt_sigaction: case SYS_rt_sigprocmask: case SYS_futex: case SYS_munmap: case SYS_madvise: return 0;
    case SYS_mmap: return -ENOMEM;
    default: return -ENOSYS;
    }
}

/* ---- the start ---- */

int main();
int __libc_start_main(int (*)(), int, char **, void (*)(void), void (*)(void), void (*)(void));
extern char __data_load[], __data_start[], __data_end[];

/* The file a program opens when it was given none, from its folder (0: none). A port sets it. */
__attribute__((weak)) const char *const __leanos_default_file = 0;

__attribute__((noreturn, used)) static void begin(void) {
    memcpy(__data_start, __data_load, (size_t)(__data_end - __data_start));
    S.mono = font_of(app_assets(), 6);
    S.brk0 = S.brk = HEAP;
    fs_init(&S.fs, SPARE_PAGE);
    S.tio = (struct termios){.c_iflag = ICRNL, .c_oflag = OPOST | ONLCR, .c_cflag = CS8, .c_lflag = ICANON | ECHO | ISIG};
    S.tio.c_cc[VMIN] = 1;

    static char names[NARGS][FS_PATH_MAX + 2];
    static u64 args[NARGS + 16];                /* argv, 0, environment, 0, the auxiliary vector */
    int argc = 1;
    long n = fs_grants(&S.fs);
    const char *d = fs_data(&S.fs);
    for (long i = 0; i < n; i++) {
        const char *path = ++d;                 /* after its rights */
        if (i == 0 && !strncmp(path, "apps/", 5)) strcpy(S.own, path);
        else if (argc < NARGS) { names[argc][0] = '/'; strcpy(names[argc++] + 1, path); }
        d += strlen(d) + 1;
    }
    if (argc == 1 && __leanos_default_file) strcpy(names[argc++], __leanos_default_file);
    strcpy(names[0], S.own[0] ? S.own + 5 : "program");
    int k = 0;
    for (; k < argc; k++) args[k] = (u64)names[k];
    args[++k] = (u64)"TERM=vt100";
    args[++k] = (u64)"HOME=.";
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
            "mov x29, #0\n mov x30, #0\n b %0" :: "S"(begin));
}
