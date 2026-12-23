/* The process server's protocol (user/proc.c): how a program in an open slot starts others,
   waits for them, and talks to them. A program calls its capability 9 with an operation, two
   numbers and, for some, a grant. The reply: x1 is a P_... status (P_OK is 0), but for START;
   x2 and x3 as each operation says. A call that has to wait is answered when it is done. */
#pragma once
#include "lib.h"

#define PROC_ENDPOINT 9

enum {
    P_START = 1,   /* the first thing every C program asks, with its large run: x1 = how it was
                      started, START_...; x2 = its process number, 0 if it has none yet. After a
                      fork, its large run is then a copy of its parent's */
    P_LEND = 2,    /* the first `arg2` bytes of the caller's code run `arg` (0 the first, then 1 the
                      second), for the FORK that follows: the server copies it, and keeps one program's at a time */
    P_FORK = 3,    /* start a copy of the caller, whose image is `arg` bytes, with the first `arg2`
                      pages of its large run (granted) but the window's: x2 = the child's number.
                      Answered once the copy is made. P_AGAIN: another is being made, start over */
    P_EXEC = 4,    /* start the program in the buffer (struct proc_exec) in the caller's place */
    P_ARGS = 5,    /* the buffer is filled with what was given to EXEC */
    P_WAIT = 6,    /* a child that ended (`arg` its number, 0: any): x2 = its number (0: none yet, and
                      `arg2` 1 says not to wait), x3 = how it ended, as wait() says it. `arg2` 2: only
                      x3 = how many have ended that nobody has waited for */
    P_EXIT = 7,    /* the caller ends, with status `arg` as wait() says it: no answer */
    P_KILL = 8,    /* stop process `arg` (0: all of the caller's; PROC_GROUP | g: those in group g), with
                      status `arg2`: the caller's own children, and theirs */
    P_PIPE = 9,    /* a new pipe, both its ends the caller's: x2 = its number */
    P_VALUE = 10,  /* a new shared number, now `arg`: x2 = its number */
    P_GET = 11,    /* x2 = the shared number `arg` */
    P_SET = 12,    /* the shared number `arg` becomes `arg2` */
    P_READ = 13,   /* up to `arg2` bytes from pipe `arg` into the buffer: x2 = how many, 0 at the end;
                      P_AGAIN while it is empty and someone can write */
    P_WRITE = 14,  /* `arg2` bytes from the buffer into pipe `arg`: x2 = how many it took;
                      P_AGAIN while it is full, P_BROKEN if nobody can read. 0 bytes: its reader's next read, once
                      the pipe is empty, finds the end once */
    P_CLOSE = 15,  /* the caller lets go of `arg`'s ends `arg2` (1 reading, 2 writing) */
    P_STATE = 16,  /* of pipe `arg`: x2 = bytes in it, x3 = STATE_... */
    P_READY = 17,  /* answered when a READ of pipe `arg` (`arg2` 1) or a WRITE (2) would not be P_AGAIN */
    P_GROUP = 19,  /* the group of process `arg` (0: the caller; or a child of its, or theirs): becomes
                      `arg2` - 1 unless that is 0; x2 = it. A family's first is in group 1, a child in its
                      parent's */
    P_RUN = 20,    /* start the program in the buffer (struct proc_run) by itself, in a free slot, with a
                      window and a family of its own: x2 = its slot. Only for a program that may reach
                      the whole card, the shell and what it starts */
    P_STOP = 21,   /* stop whatever program runs in open slot `arg`: for the same programs only */
    P_IGNORE = 18, /* the signals the caller ignores, bit s-1 for signal s: a KILL with one leaves it be */
};
enum { P_OK = 0, P_BAD = 1, P_FULL = 2, P_NONE = 3, P_AGAIN = 4, P_BROKEN = 5, P_NOT_FOUND = 6, P_NOT_PROGRAM = 7, P_DENIED = 8,
       P_REFUSED = 9 };
enum { START_FRESH = 0, START_FORK = 1, START_EXEC = 2 };
enum { STATE_READER_WAITS = 1, STATE_NO_WRITER = 2, STATE_NO_READER = 4 };

#define PROC_GROUP (1UL << 32)            /* with KILL */
#define PROC_BUF_PAGES 4                  /* the buffer a program lends: the one it lends the file server */
#define PROC_CHUNK (PROC_BUF_PAGES * 4096)
#define PROC_OBJECTS 32                   /* pipes and shared numbers, for all */

/* What EXEC is given: the server reads the first three, and keeps the rest for the program. */
struct proc_exec {
    char path[208];                       /* from the top of the card: in bin/ */
    unsigned close_read, close_write;     /* ends not to pass on, a bit for each object */
    char rest[];
};

/* What RUN is given: a program, whether it may use the network, and files for it, `files` of them
   (7 at most), each a path from the top and a 0. It gets those, its own folder, and nothing else. */
struct proc_run {
    char path[208];
    unsigned net, files;
    char rest[];
};

/* The pages of the large run a copy leaves out: a window's pixels, and room after them. */
#define PROC_HOLE_FIRST 64
#define PROC_HOLE_END 285
#define PROC_MAX_PAGES 1024
