/* The process server: programs that start programs. A program in an open slot asks it to
   start a copy of itself (fork), to put another program in its place (exec), to wait for what it
   started, and for pipes; the shell also asks it for programs by themselves (RUN). It is the only one,
   with Apps, that holds the open slots'
   launch capabilities; the programs it serves hold none.

   What it reads and hands on, it asks the file server for as the program it serves (FS_FOR), so no
   program gets from it what it may not reach. What a child gets is what its parent has, and no more. The file server copies the parent's
   paths to it (FS_INHERIT). It never gets the network. Pipes and shared numbers belong to the
   processes that hold an end, by the kernel's badge, which no program can choose.

   A program started by Apps or RUN, and all that come from it, are a family, of FAMILY slots
   at most, so no program can take them all. When the first of them ends, so do the others: what
   closes a program closes what it started.

   The server asks the kernel now and then whether its programs still run (each slot's status,
   and the measurement of what is in it), so one that a fault stopped, or the user, is noticed.

   Memory: the state in the data pages; in the large run (capability 12) the image being
   loaded, what each EXEC gave, and the pipes.

   Capabilities are numbered by their place, and the kernel takes back what a slot lent when that slot
   starts again, whoever starts it: then those after move down. So the server keeps none from one
   request to the next, but one: the memory of a parent waiting for its copy, always the first after
   the server's own (HELD). What a request lends is used, checked by the kernel, and dropped at once.
   A request that must wait lends nothing (P_READY). */
#include "lib.h"
#include "fs.h"
#include "elf.h"
#include "elfload.h"
#include "proc.h"
#include "net.h"

#define EP 4
#define LAUNCH 6                          /* slot 10's launch capability; slots 11 to 15 follow */
#define MY_LARGE 12
#define MY_NET 13
#define HELD 15                           /* the manifest gives 0 to 13, and 14 is the file server's buffer */
#define FIRST 10
#define SLOTS 6
#define NPROC 16
#define FAMILY 4
#define SPARE_AT 64
#define LARGE_AT 1024
#define IMG PAGE(LARGE_AT)
#define STORE(slot) PAGE(LARGE_AT + 512 + ((slot) - FIRST) * PROC_BUF_PAGES)
#define PIPE_SIZE 16384UL
#define PIPE(o) PAGE(LARGE_AT + 536 + (u64)(o) * 4)
#define LENT_AT 2048                      /* a parent's code, or its memory */
#define CHILD_AT 3072                     /* its child's */
#define BUF_AT 4096                       /* a request's buffer */
#define SIGKILLED 9

enum { NO = 0, STARTING, RUNNING, ENDED };        /* a process */
enum { K_FREE = 0, K_PIPE, K_VALUE };             /* an object */

struct proc {
    int state, slot, parent, root;                /* parent: -1 none; root: the first of its family */
    int start;                                    /* START_..., while STARTING */
    u64 pid, status, hash[2];
    u64 ignores;                                  /* signals, a bit each */
    u64 group;
};
struct object {
    int kind, eof;
    unsigned readers, writers;                    /* the processes that hold each end, a bit each */
    u64 head, len, value;
};
struct wait {                                     /* a request not answered yet, one for each slot */
    u64 op, arg, arg2;
    u64 reply;                                    /* + 1 */
};
struct server {
    struct fs_client fs;
    struct proc p[NPROC];
    struct object o[PROC_OBJECTS];
    struct wait w[SLOTS];
    int now[SLOTS];                               /* the process in each slot, + 1 */
    int image, pieces;                            /* whose code is in the image's place (its slot; 0:
                                                     nobody's), and how many of its two runs */
    int forking;                                  /* the slot of the parent waiting for its copy, or 0 */
    u64 next_pid;
};
#define S ((struct server *)DATA)
_Static_assert(sizeof(struct server) <= 8 * 4096, "the data pages");
_Static_assert(536 + PROC_OBJECTS * 4 <= 1024, "the large run");
_Static_assert(PROC_BUF_PAGES == FS_BUF_PAGES, "a program lends one buffer to both servers");

static void copy(void *d, const void *s, u64 n) {
    u64 *a = d;
    const u64 *b = s;
    for (; n >= 8; n -= 8) *a++ = *b++;
    char *c = (char *)a;
    const char *e = (const char *)b;
    while (n--) *c++ = *e++;
}

static void note(const char *a, u64 pid, const char *b, u64 slot) {
    struct line l = {.n = 0};
    put_s(&l, "proc: ");
    put_s(&l, a);
    put_dec(&l, pid);
    put_s(&l, b);
    put_dec(&l, slot);
    put_s(&l, "\n");
    flush(&l);
}

/* Let go of everything lent but the parent's memory a fork waits with. */
static void drop_lent(void) {
    u64 from = HELD + (S->forking != 0);
    while (sys1(SYS_CAPINFO, from).status == OK) sys1(SYS_DROP, from);
}

/* Answer slot k's request. */
static void answer(int k, u64 st, u64 a, u64 b) {
    struct wait *w = &S->w[k];
    if (w->reply) sys(SYS_REPLY, w->reply - 1, st, a, b, 0);
    w->reply = 0;
    w->op = 0;
}

/* Whether capability `cap` - 1 is a run of `pages` pages with these rights. */
static int run_of(u64 cap, u64 pages, u64 rights) {
    if (!cap) return 0;
    struct res r = sys1(SYS_CAPINFO, cap - 1);
    return r.status == OK && r.x[2] == 0 && r.x[3] == pages && (r.x[1] & rights) == rights;
}

/* The buffer a request lent (capability grant - 1), mapped, or 0. */
static char *lent_buffer(u64 grant) {
    if (!run_of(grant, PROC_BUF_PAGES, R | W)) return 0;
    if (sys2(SYS_MAP, grant - 1, BUF_AT).status != OK) return 0;
    return (char *)PAGE(BUF_AT);
}
static void unmap_buffer(void) { sys2(SYS_UNMAP, BUF_AT, PROC_BUF_PAGES); }

/* ---- processes ---- */

static int alive(int i) { return S->p[i].state == STARTING || S->p[i].state == RUNNING; }

static int new_proc(int slot, int parent) {
    for (int i = 0; i < NPROC; i++)
        if (S->p[i].state == NO) {
            struct proc *p = &S->p[i];
            *p = (struct proc){.state = RUNNING, .slot = slot, .parent = parent, .root = parent < 0 ? i : S->p[parent].root,
                               .pid = ++S->next_pid, .group = parent < 0 ? 1 : S->p[parent].group};
            S->now[slot - FIRST] = i + 1;
            return i;
        }
    return -1;
}

static void measure(struct proc *p) {
    struct res r = sys1(SYS_BOOTINFO, (u64)p->slot);
    p->hash[0] = r.x[2];
    p->hash[1] = r.x[3];
}

static void let_go(struct object *o, int i, u64 ends) {
    if (ends & 1) o->readers &= ~(1u << i);
    if (ends & 2) o->writers &= ~(1u << i);
    if (!o->readers && !o->writers) o->kind = K_FREE;
}

/* Process i is over: it holds nothing, its children have no parent, and its own parent may ask
   how it ended. The first of a family takes the others with it. */
static void ended(int i, u64 status) {
    struct proc *p = &S->p[i];
    int k = p->slot - FIRST;
    if (!alive(i)) return;
    if (p->state == STARTING && p->start == START_FORK && S->forking) {    /* its parent waits for it */
        int a = S->forking - FIRST;
        S->forking = 0;
        drop_lent();
        answer(a, P_FULL, 0, 0);
    }
    p->state = ENDED;
    p->status = status;
    S->now[k] = 0;
    answer(k, P_BAD, 0, 0);                       /* nobody hears it, but its reply slot is free again */
    if (S->image == p->slot) S->image = 0;
    if (S->forking == p->slot) { S->forking = 0; drop_lent(); }
    for (int o = 0; o < PROC_OBJECTS; o++) if (S->o[o].kind) let_go(&S->o[o], i, 3);
    int first = p->root == i;
    note("process ", p->pid, " ended, slot ", (u64)p->slot);
    for (int j = 0; j < NPROC; j++) {
        struct proc *c = &S->p[j];
        if (j == i || c->state == NO) continue;
        if (first && c->root == i && alive(j)) {
            c->parent = -1;
            sys1(SYS_STOP, LAUNCH + (u64)c->slot - FIRST);
            ended(j, SIGKILLED);
        } else if (c->parent == i) {
            c->parent = -1;
            if (c->state == ENDED) c->state = NO;
        }
    }
    if (p->parent < 0) p->state = NO;
}

static void stop(int i, u64 status) {
    if (!alive(i)) return;
    sys1(SYS_STOP, LAUNCH + (u64)S->p[i].slot - FIRST);
    ended(i, status);
}

/* Those that stopped without a word: a fault, Force Quit, a window's close button; or
   whose slot another program has by now. */
static void look(void) {
    for (int i = 0; i < NPROC; i++) {
        struct proc *p = &S->p[i];
        if (!alive(i)) continue;
        struct res r = sys1(SYS_BOOTINFO, (u64)p->slot);
        if (r.x[4] != 1 || r.x[2] != p->hash[0] || r.x[3] != p->hash[1]) ended(i, SIGKILLED);
    }
}

/* The process in slot k, made one if it asks for the first time: the first of a family. */
static int caller(int k) {
    if (S->now[k]) return S->now[k] - 1;
    int i = new_proc(FIRST + k, -1);
    if (i >= 0) measure(&S->p[i]);
    return i;
}

static int descends(int j, int from) {
    for (int n = 0; j >= 0 && n < NPROC; n++) {
        j = S->p[j].parent;
        if (j == from) return 1;
    }
    return 0;
}

static int family(int root) {
    int n = 0;
    for (int i = 0; i < NPROC; i++) n += alive(i) && S->p[i].root == root;
    return n;
}

/* The caller's code run `n`, copied into the image's place: from the first on, one program's. */
static u64 do_lend(int k, u64 n, u64 len, u64 grant) {
    if (n > 1 || len > (n ? MORE_MAX : FIRST_MAX) || !run_of(grant, n ? 496 : 16, R | X)) return P_BAD;
    if (n && (S->image != FIRST + k || S->pieces != 1)) return P_AGAIN;
    if (sys2(SYS_MAP, grant - 1, LENT_AT).status != OK) return P_BAD;
    copy((char *)IMG + (n ? FIRST_MAX : 0), (void *)PAGE(LENT_AT), (len + 15) & ~15UL);
    sys2(SYS_UNMAP, LENT_AT, n ? 496 : 16);
    S->image = FIRST + k;
    S->pieces = n ? 2 : 1;
    return P_OK;
}

static u64 do_fork(int k, int i, u64 grant) {
    u64 len = S->w[k].arg, pages = S->w[k].arg2;
    if (S->forking || S->image != FIRST + k || S->pieces != 2) return P_AGAIN;
    if (len <= FIRST_MAX || len > IMAGE_MAX || pages < PROC_HOLE_END || pages > PROC_MAX_PAGES) return P_BAD;
    if (grant != HELD + 1 || !run_of(grant, PROC_MAX_PAGES, R)) return P_BAD;
    if (family(S->p[i].root) >= FAMILY) return P_FULL;
    int slot = -1;                                /* from the last: Apps and RUN start from the first */
    for (int s = FIRST + SLOTS - 1; s >= FIRST && slot < 0; s--)
        if (!S->now[s - FIRST] && sys1(SYS_BOOTINFO, (u64)s).x[4] != 1) slot = s;
    if (slot < 0) return P_FULL;
    int c = new_proc(slot, i);
    if (c < 0) return P_FULL;
    struct proc *p = &S->p[c];
    fs_path(&S->fs, "");
    int ok = fs_call(&S->fs, FS_INHERIT, (u64)(FIRST + k) | (u64)slot << 8).x[1] == FS_OK;
    ok = ok && sys(SYS_EXEC, LAUNCH + (u64)slot - FIRST, IMG, len, 0, 0).status == OK;
    S->image = 0;
    if (!ok) { p->state = NO; S->now[slot - FIRST] = 0; return P_FULL; }
    p->state = STARTING;
    p->start = START_FORK;
    measure(p);
    for (int o = 0; o < PROC_OBJECTS; o++) {
        struct object *b = &S->o[o];
        if (b->readers >> i & 1) b->readers |= 1u << c;
        if (b->writers >> i & 1) b->writers |= 1u << c;
    }
    S->forking = FIRST + k;                       /* the grant stays, HELD */
    note("process ", p->pid, " forked, slot ", (u64)slot);
    return P_OK;                                  /* answered when the child has its memory */
}

/* What follows is asked of the file server for slot k; whether that may reach the whole card. */
static int ask_for(int k) {
    fs_path(&S->fs, "");
    struct res r = fs_call(&S->fs, FS_FOR, (u64)(FIRST + k));
    return r.x[1] == FS_OK && r.x[2];
}

static void run_note(const char *what, const char *a, const char *b, const char *c) {
    struct line l = {.n = 0};
    put_s(&l, what);
    put_s(&l, a);
    put_s(&l, b);
    put_s(&l, c);
    put_s(&l, "\n");
    flush(&l);
}

/* RUN: as Apps starts a program, but with the files and the network the user says. */
static u64 do_run(int k, u64 grant, u64 *slot) {
    if (!ask_for(k)) return P_DENIED;
    char *buf = lent_buffer(grant);
    if (!buf) return P_BAD;
    struct proc_run *x = (struct proc_run *)STORE(FIRST + k);
    copy(x, buf, PROC_CHUNK);
    unmap_buffer();
    x->path[FS_PATH_MAX] = 0;
    ((char *)x)[PROC_CHUNK - 1] = 0;
    char folder[FS_PATH_MAX + 1] = "apps/", icon[FS_PATH_MAX + 1];
    const char *name = x->path;
    int n = 0;
    for (const char *p = x->path; *p; p++) if (*p == '/') name = p + 1;
    for (; x->path[n]; n++) icon[n] = x->path[n];
    if (!name[0] || n > FS_PATH_MAX - 5 || x->files >= FS_GRANTS_PER_SLOT) return P_BAD;
    for (int i = 0; i < 6; i++) icon[n + i] = ".icon"[i];
    for (n = 0; name[n] && n < FS_NAME_MAX; n++) folder[5 + n] = name[n];
    folder[5 + n] = 0;
    u64 len = 0, first = 0;
    if (fs_stat(&S->fs, x->path, 0) != FS_FILE) return P_NOT_FOUND;
    S->image = 0;
    const char *why = elf_load(&S->fs, x->path, (unsigned char *)IMG, &len, &first);
    if (why) { run_note("proc: run ", name, " -> ", why); return P_NOT_PROGRAM; }
    long size = fs_read(&S->fs, icon);
    image_add_icon((unsigned char *)IMG, &len, first, (const unsigned char *)fs_data(&S->fs), size > 0 ? (u64)size : 0, name);
    int to = -1;
    for (int s = FIRST; s < FIRST + SLOTS && to < 0; s++)
        if (!S->now[s - FIRST] && sys1(SYS_BOOTINFO, (u64)s).x[4] != 1) to = s;
    if (to < 0) return P_FULL;
    fs_unshare(&S->fs, (u64)to);                  /* what the slot's last program was given */
    fs_path(&S->fs, folder);
    if (fs_call(&S->fs, FS_HAND, (u64)to | 3 << 8 | 1 << 16).x[1] != FS_OK) return P_REFUSED;
    const char *f = x->rest;
    int refused = 0;
    for (unsigned i = 0; i < x->files && f < (char *)x + PROC_CHUNK; i++) {
        fs_path(&S->fs, f);
        int ok = fs_call(&S->fs, FS_HAND, (u64)to | 3 << 8).x[1] == FS_OK;
        refused |= !ok;
        struct line l = {.n = 0};
        put_s(&l, "proc: gave ");
        put_s(&l, name);
        put_s(&l, " ");
        put_s(&l, f);
        put_s(&l, ok ? " -> ok\n" : " -> refused\n");
        flush(&l);
        while (*f) f++;
        f++;
    }
    if (refused) return P_REFUSED;
    if (sys(SYS_EXEC, LAUNCH + (u64)to - FIRST, IMG, len, 0, 0).status != OK) return P_FULL;
    /* the network: for this program, or taken from what ran in the slot before */
    struct res r = sys(SYS_CALL, MY_NET, NET_ALLOW, (u64)to | (u64)(x->net == 1) << 8, 0, S->fs.cap);
    struct line l = {.n = 0};
    put_s(&l, "proc: run ");
    put_s(&l, name);
    put_s(&l, " -> slot ");
    put_dec(&l, (u64)to);
    if (x->net == 1) put_s(&l, r.status == OK && r.x[1] == NET_OK ? ", with the network" : ", but the network service did not answer");
    put_s(&l, "\n");
    flush(&l);
    *slot = (u64)to;
    return P_OK;
}

static int same_path(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

static u64 do_exec(int k, int i, u64 grant) {
    struct proc *p = &S->p[i];
    char *buf = lent_buffer(grant);
    if (!buf) return P_BAD;
    struct proc_exec *x = (struct proc_exec *)STORE(FIRST + k);
    copy(x, buf, PROC_CHUNK);
    unmap_buffer();
    x->path[sizeof x->path - 1] = 0;
    u64 len = 0, first = 0;
    int whole = ask_for(k);
    if (fs_stat(&S->fs, x->path, 0) != FS_FILE) return P_NOT_FOUND;
    S->image = 0;
    if (elf_load(&S->fs, x->path, (unsigned char *)IMG, &len, &first)) return P_NOT_PROGRAM;
    if (len < FIRST_MAX) len = FIRST_MAX;
    for (int o = 0; o < PROC_OBJECTS; o++)
        if (S->o[o].kind) let_go(&S->o[o], i, (x->close_read >> o & 1) | (x->close_write >> o & 1) << 1);
    sys1(SYS_STOP, LAUNCH + (u64)k);
    answer(k, P_BAD, 0, 0);                       /* the one that asked is gone */
    if (sys(SYS_EXEC, LAUNCH + (u64)k, IMG, len, 0, 0).status != OK) { ended(i, SIGKILLED); return P_OK; }
    /* the shell's own network commands, and nothing else it starts, may use the network */
    static const char nets[][10] = {"bin/ping", "bin/get", "bin/ip", "bin/ntp", "bin/ssh"};
    for (int n = 0; whole && n < 5; n++)
        if (same_path(x->path, nets[n]))
            sys(SYS_CALL, MY_NET, NET_ALLOW, (u64)(FIRST + k) | (n == 3 ? 3UL : 1UL) << 8, 0, S->fs.cap);
    p->state = STARTING;
    p->start = START_EXEC;
    measure(p);
    note("process ", p->pid, " became another program, slot ", (u64)p->slot);
    return P_OK;
}

/* A program's first call. A child of a fork gets its parent's memory now: both wait. */
static void do_start(int k, u64 grant) {
    int i = S->now[k] - 1;
    if (i >= 0 && S->p[i].state == RUNNING) { ended(i, SIGKILLED); i = -1; }     /* the slot's last program */
    if (i < 0) { answer(k, START_FRESH, 0, 0); return; }
    struct proc *p = &S->p[i];
    if (p->start == START_FORK) {
        /* both maps must work before anything is copied: with the parent's memory taken back,
           the child's would be HELD, and there would be no second */
        int ok = S->forking && p->parent >= 0 && S->p[p->parent].slot == S->forking && grant == HELD + 2 &&
                 run_of(HELD + 1, PROC_MAX_PAGES, R) && run_of(grant, PROC_MAX_PAGES, R | W) &&
                 sys2(SYS_MAP, HELD, LENT_AT).status == OK && sys2(SYS_MAP, HELD + 1, CHILD_AT).status == OK;
        if (ok) {
            u64 pages = S->w[S->forking - FIRST].arg2;
            copy((void *)PAGE(CHILD_AT), (void *)PAGE(LENT_AT), PROC_HOLE_FIRST * 4096);
            copy((void *)PAGE(CHILD_AT + PROC_HOLE_END), (void *)PAGE(LENT_AT + PROC_HOLE_END),
                 (pages - PROC_HOLE_END) * 4096);
        }
        sys2(SYS_UNMAP, CHILD_AT, PROC_MAX_PAGES);
        sys2(SYS_UNMAP, LENT_AT, PROC_MAX_PAGES);
        if (!ok) { stop(i, SIGKILLED); return; }
        p->state = RUNNING;
        int a = S->forking - FIRST;
        S->forking = 0;
        answer(a, P_OK, p->pid, 0);
    }
    p->state = RUNNING;
    answer(k, (u64)p->start, p->pid, 0);
}

/* ---- what may have to wait ---- */

/* Try slot k's request; whether it was answered. */
static int attempt(int k) {
    struct wait *w = &S->w[k];
    int i = S->now[k] - 1;
    if (w->op == P_WAIT) {
        int any = 0;
        u64 ended = 0;
        for (int j = 0; j < NPROC; j++) {
            struct proc *c = &S->p[j];
            if (c->state == NO || c->parent != i || (w->arg && c->pid != w->arg)) continue;
            any = 1;
            if (c->state != ENDED) continue;
            ended++;
            if (w->arg2 == 2) continue;
            c->state = NO;
            answer(k, P_OK, c->pid, c->status);
            return 1;
        }
        if (any && !w->arg2) return 0;
        answer(k, any ? P_OK : P_NONE, 0, ended);
        return 1;
    }
    if (w->op != P_READY) return 0;
    struct object *o = &S->o[w->arg];
    if (w->arg2 & 1 ? !o->len && !o->eof && (o->writers & ~(1u << i)) : o->len == PIPE_SIZE && o->readers) return 0;
    answer(k, P_OK, 0, 0);
    return 1;
}

/* Bytes in or out of a pipe, now. */
static void move(int k, int i, u64 grant) {
    struct wait *w = &S->w[k];
    struct object *o = &S->o[w->arg];
    char *ring = (char *)PIPE(w->arg);
    u64 n = 0;
    if (w->op == P_READ && !o->len) {
        int more = !o->eof && (o->writers & ~(1u << i));
        o->eof = 0;
        answer(k, more ? P_AGAIN : P_OK, 0, 0);
        return;
    }
    if (w->op == P_WRITE) {
        if (!w->arg2) o->eof = 1;
        if (!o->readers || !w->arg2 || o->len == PIPE_SIZE) {
            answer(k, !o->readers ? P_BROKEN : !w->arg2 ? P_OK : P_AGAIN, 0, 0);
            return;
        }
    }
    char *b = lent_buffer(grant);
    if (!b) { answer(k, P_BAD, 0, 0); return; }
    if (w->op == P_READ) {
        for (; n < w->arg2 && o->len; n++, o->len--) { b[n] = ring[o->head]; o->head = (o->head + 1) % PIPE_SIZE; }
    } else
        for (; n < w->arg2 && o->len < PIPE_SIZE; n++, o->len++) ring[(o->head + o->len) % PIPE_SIZE] = b[n];
    unmap_buffer();
    answer(k, P_OK, n, 0);
}

/* What one request changed may let others go on. */
static void settle(void) {
    for (int again = 1; again;) {
        again = 0;
        for (int k = 0; k < SLOTS; k++) if (S->w[k].op && S->now[k]) again |= attempt(k);
    }
}

/* ---- requests ---- */

static void serve(int k, u64 grant) {
    struct wait *w = &S->w[k];
    u64 op = w->op, arg = w->arg;
    if (op == P_START) { do_start(k, grant); return; }
    int i = caller(k);
    if (i < 0) { answer(k, P_FULL, 0, 0); return; }
    if (op == P_LEND) { answer(k, do_lend(k, arg, w->arg2, grant), 0, 0); return; }
    if (op == P_FORK) {
        u64 st = do_fork(k, i, grant);
        if (st != P_OK) answer(k, st, 0, 0);
        return;
    }
    if (op == P_EXEC) {
        u64 st = do_exec(k, i, grant);
        if (st != P_OK) answer(k, st, 0, 0);
        return;
    }
    if (op == P_RUN) {
        u64 slot = 0, st = do_run(k, grant, &slot);
        answer(k, st, slot, 0);
        return;
    }
    if (op == P_STOP) {
        if (arg < FIRST || arg >= FIRST + SLOTS) { answer(k, P_BAD, 0, 0); return; }
        if (!ask_for(k)) { answer(k, P_DENIED, 0, 0); return; }
        int was = sys1(SYS_STOP, LAUNCH + arg - FIRST).status == OK;
        fs_unshare(&S->fs, arg);              /* its files are its no more */
        struct line l = {.n = 0};
        put_s(&l, "proc: stop ");
        put_dec(&l, arg);
        put_s(&l, was ? " -> stopped\n" : " -> nothing running\n");
        flush(&l);
        answer(k, was ? P_OK : P_NONE, 0, 0);
        return;
    }
    if (op == P_ARGS) {
        char *b = lent_buffer(grant);
        if (b) { copy(b, (void *)STORE(FIRST + k), PROC_CHUNK); unmap_buffer(); }
        answer(k, b ? P_OK : P_BAD, 0, 0);
        return;
    }
    if (op == P_EXIT) { stop(i, arg); return; }
    if (op == P_GROUP) {
        for (int j = 0; j < NPROC; j++)
            if (alive(j) && (arg ? S->p[j].pid == arg && (j == i || descends(j, i)) : j == i)) {
                if (w->arg2) S->p[j].group = (unsigned)(w->arg2 - 1);
                answer(k, P_OK, S->p[j].group, 0);
                return;
            }
        answer(k, P_NONE, 0, 0);
        return;
    }
    if (op == P_IGNORE) { S->p[i].ignores = arg; answer(k, P_OK, 0, 0); return; }
    if (op == P_KILL) {
        int n = 0;
        u64 status = w->arg2;
        for (int j = 0; j < NPROC; j++)
            if (alive(j) && j != i && (!arg || S->p[j].pid == arg || (PROC_GROUP | S->p[j].group) == arg) && descends(j, i)) {
                n++;
                if (status && status != SIGKILLED && status <= 64 && (S->p[j].ignores >> (status - 1) & 1)) continue;
                if (!status) continue;
                stop(j, status);
                if (!arg || arg & PROC_GROUP) j = -1;     /* it had children, perhaps: they lost their parent */
            }
        answer(k, n || !arg ? P_OK : P_NONE, 0, 0);
        return;
    }
    if (op == P_PIPE || op == P_VALUE) {
        for (int o = 0; o < PROC_OBJECTS; o++)
            if (S->o[o].kind == K_FREE) {
                S->o[o] = (struct object){.kind = op == P_PIPE ? K_PIPE : K_VALUE, .readers = 1u << i, .writers = 1u << i, .value = arg};
                answer(k, P_OK, (u64)o, 0);
                return;
            }
        answer(k, P_FULL, 0, 0);
        return;
    }
    /* the rest name an object, and need an end of it */
    struct object *o = arg < PROC_OBJECTS ? &S->o[arg] : 0;
    int reads = o && o->kind && (o->readers >> i & 1), writes = o && o->kind && (o->writers >> i & 1);
    if (op == P_WAIT) {}
    else if (!reads && !writes) { answer(k, P_BAD, 0, 0); return; }
    else if (op == P_CLOSE) { let_go(o, i, w->arg2); answer(k, P_OK, 0, 0); return; }
    else if (o->kind == K_VALUE) {
        if (op == P_SET) o->value = w->arg2;
        answer(k, op == P_SET || op == P_GET ? P_OK : P_BAD, o->value, 0);
        return;
    } else if (op == P_STATE) {
        u64 st = (o->writers & ~(1u << i) ? 0 : STATE_NO_WRITER) | (o->readers & ~(1u << i) ? 0 : STATE_NO_READER);
        for (int j = 0; j < SLOTS; j++)
            if (S->w[j].op == P_READY && (S->w[j].arg2 & 1) && S->w[j].arg == arg) st |= STATE_READER_WAITS;
        answer(k, P_OK, o->len, st);
        return;
    } else if (op == P_READY && (w->arg2 & 1 ? reads : writes)) {}
    else if (((op == P_READ && reads) || (op == P_WRITE && writes)) && w->arg2 <= PROC_CHUNK) move(k, i, grant);
    else answer(k, P_BAD, 0, 0);
    /* WAIT and READY: settle() answers now, or later */
}

__attribute__((section(".text.start"))) void _start(void) {
    sys2(SYS_MAP, FS_SPARE, SPARE_AT);
    sys2(SYS_MAP, MY_LARGE, LARGE_AT);
    fs_init(&S->fs, SPARE_AT);
    struct fs_space space;
    fs_space(&S->fs, &space);                     /* makes capability 14 */
    if (S->fs.cap != HELD) { print("proc: no buffer for the file server\n"); exit_task(); }
    S->next_pid = 1;                              /* 1 is what a program calls itself before it asks */
    for (;;) {
        int any = 0;
        for (int i = 0; i < NPROC; i++) any |= S->p[i].state != NO;
        struct res r = any ? sys2(SYS_RECVT, EP, 50) : sys1(SYS_RECV, EP);
        look();
        if (r.status == OK) {
            u64 badge = r.x[1], grant = r.x[5], reply = r.x[6];
            int k = (int)badge - FIRST;
            if (!reply || k < 0 || k >= SLOTS || S->w[k].op) {     /* a plain send: nobody to answer */
                if (reply) sys(SYS_REPLY, reply - 1, P_BAD, 0, 0, 0);
            } else {
                S->w[k] = (struct wait){.op = r.x[2], .arg = r.x[3], .arg2 = r.x[4], .reply = reply};
                serve(k, grant);
            }
        }
        drop_lent();
        settle();
    }
}
