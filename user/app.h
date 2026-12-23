/* The client side of the display server's protocol.

   An app draws its window into its own spare run, after its assets, and hands the display
   server a read-only capability to exactly those pages. Then it asks, over and over, for its
   next event; the display answers when it has one. EV_CLOSE means the window's close button
   was clicked: the window is gone, and an app with one window should stop.

   An app may open more windows (app_window_at). Each has a number, 0 for its first, then
   the lowest the app is not using; one wait hears the events of all of them, the oldest
   first, and each event says which window it is for (event.win). The display holds one
   waiting call per program, however many windows it has. An app closes a window of its
   own with app_close; one whose close button was clicked is gone when the app hears its
   EV_CLOSE. An app with one window never sees any of this: its events are all for 0.

   A window hears a click in it as EV_DOWN (a, b: where, in the window's pixels), the press
   alone. One opened with app_open_drag hears a drag as well: from a press in it until the
   button comes up, every move (EV_MOVE) and the release (EV_UP) are its, wherever the
   pointer goes (off its left or top edge: negative, so take a and b as int). Moves it has
   not taken yet are merged, so a slow program hears where the pointer is now. It hears the
   right button too, and only it does: a right press in it is EV_RDOWN, then the moves and
   the release (EV_RUP), in the same way. Whichever button pressed first holds the pointer
   until it comes up; the other's press and release, meanwhile, are not heard (but a left
   press ends a hold whose release was lost, and so does a right press a right hold). A
   right press anywhere else (another window, a title bar, the dock, the menu bar, the
   desktop) does nothing at all. */
#pragma once
#include "lib.h"
#include "gfx.h"
#include "assets.h"

enum { OP_OPEN = 1, OP_WAIT = 2, OP_SET = 3, OP_POLL = 4, OP_ICON = 5, OP_START = 6, OP_RAISE = 7, OP_PENDING = 8,
       OP_ZONE = 9, OP_COPY = 10, OP_CLOSE = 12, OP_OPEN_WITH = 13, OP_PROGRAM = 14 };   /* 11: no request (none reads the clipboard) */
enum { EV_NONE = 0, EV_KEY = 1, EV_DOWN = 2, EV_UP = 3, EV_MOVE = 4, EV_CLOSE = 5, EV_LAUNCH = 6, EV_COPY = 7,
       EV_PASTE = 8, EV_RDOWN = 9, EV_RUP = 10 };
/* The arrow keys and the keys above them, as EV_KEY codes: the input driver turns what a
   terminal sends (ESC [ A..D, ESC [ H, ESC [ 3 ~ and so on, user/input.c) into these, and
   the USB driver a keyboard's keys. KEY_DELETE deletes forward; Backspace is 127.

   Held with Shift, the arrows, Home, End, Page Up and Page Down are keys of their own,
   KEY_SHIFT_UP to KEY_SHIFT_PGDN, in the same order (a terminal sends ESC [ 1 ; 2 A and the
   like): KEY_UNSHIFTED(k) is the key without Shift, for a program that only wants to know
   which way. Shift with any other of these keys (Delete, a function key) is that key alone.
   The function keys are KEY_F(1) to KEY_F(12). The display keeps F11 (it zooms the window in
   front, as its green button does) and hands the others to the window in front, as any key.
   Every code is below 256, so none is a letter when a program takes it as a char. */
enum { KEY_UP = 128, KEY_DOWN = 129, KEY_RIGHT = 130, KEY_LEFT = 131,
       KEY_HOME = 132, KEY_END = 133, KEY_DELETE = 134, KEY_PGUP = 135, KEY_PGDN = 136,
       KEY_SHIFT_UP = 137, KEY_SHIFT_DOWN = 138, KEY_SHIFT_RIGHT = 139, KEY_SHIFT_LEFT = 140,
       KEY_SHIFT_HOME = 141, KEY_SHIFT_END = 142, KEY_SHIFT_PGUP = 143, KEY_SHIFT_PGDN = 144,
       KEY_F1 = 145, KEY_F12 = 156 };
#define KEY_F(n) (KEY_F1 - 1 + (n))
#define KEY_IS_SHIFTED(k) ((k) >= KEY_SHIFT_UP && (k) <= KEY_SHIFT_PGDN)
#define KEY_UNSHIFTED(k) ((k) < KEY_SHIFT_UP || (k) > KEY_SHIFT_PGDN ? (k) : (k) <= KEY_SHIFT_END ? (k) - 9 : (k) - 8)
enum { SET_BACKGROUND = 1, SET_ZONE = 2 };

#define SPARE 3
#define SPARE_PAGE 64       /* where an app maps its spare run: assets first */
#define APP_WIN_OFFSET 64   /* the window's pixels, this many pages into the spare run */
#define APP_WIN_PAGES 164   /* the most a window may use: the spare run's 228 pages less the assets' 64 */

/* win: which of the program's windows the event is for (0: its first). The display sends it
   in the kind word, from bit EV_WIN up: a program with one window gets the kind alone. */
struct event { u64 kind, a, b, win; };
#define EV_WIN 8
#define OPEN_DRAG (1UL << 32) /* in OPEN's size word: the window hears drags (app_open_drag) */

#define NSLOTS 17  /* program slots in the manifest */

/* Map the spare run (read-write, the app's own) and return its assets. */
static inline const unsigned char *app_assets(void) {
    sys2(SYS_MAP, SPARE, SPARE_PAGE);
    return (const unsigned char *)PAGE(SPARE_PAGE);
}

static inline struct surface app_surface_at(u64 offset, int w, int h) {
    return surface_of((unsigned *)PAGE(SPARE_PAGE + offset), w, h);
}
static inline struct surface app_surface(int w, int h) { return app_surface_at(APP_WIN_OFFSET, w, h); }

/* Ask the display for a window showing the pixels app_surface_at(offset) returns; its
   number goes in *id. `drag`: OPEN_DRAG, or 0. app_open_cap: the pixels in capability `cap`. */
static inline u64 app_open_cap(u64 cap, u64 offset, int w, int h, u64 drag, const char *title, u64 *id) {
    u64 pages = ((u64)w * (u64)h * 4 + 4095) / 4096, t = 0;
    for (int i = 0; i < 8 && title[i]; i++) t |= (u64)(unsigned char)title[i] << (8 * i);
    struct res ro = sys(SYS_DERIVE, cap, R, offset, pages, 0);
    if (ro.status != OK) return ro.status;
    struct res r = sys(SYS_CALL, ENDPOINT, OP_OPEN, drag | (u64)w << 16 | (u64)h, t, ro.x[1] + 1);
    if (r.status != OK || r.x[1] != 0) return BAD_ARG;
    *id = r.x[2];
    /* If the loader put this program's icon and name in its image (pages 12-15 of the code
       run, see elf.h), lend the display those pages, for the title bar and the dock, with the
       code run's read and execute rights: the display takes a name only from pages that can
       execute, and those are only ever a program's own code run, which nothing can write. A
       large program has its name alone, in the last page. */
    int icon = *(const volatile unsigned *)PAGE(12) == 0x43494e4cu;
    if (icon || *(const volatile unsigned *)PAGE(15) == 0x4d4e4e4cu) {
        struct res ic = sys(SYS_DERIVE, 0, R | X, icon ? 12 : 15, icon ? 4 : 1, 0);
        if (ic.status == OK) sys(SYS_CALL, ENDPOINT, OP_ICON, 0, 0, ic.x[1] + 1);
    }
    return OK;
}
static inline u64 app_open_as(u64 offset, int w, int h, u64 drag, const char *title, u64 *id) {
    return app_open_cap(SPARE, offset, w, h, drag, title, id);
}
static inline u64 app_open_id(u64 offset, int w, int h, const char *title, u64 *id) {
    return app_open_as(offset, w, h, 0, title, id);
}
static inline u64 app_open_at(u64 offset, int w, int h, const char *title) {
    u64 id;
    return app_open_id(offset, w, h, title, &id);
}
static inline u64 app_open(int w, int h, const char *title) { return app_open_at(APP_WIN_OFFSET, w, h, title); }

/* A window that hears drags, and the right button (see the top), its pixels `offset` pages
   into the spare run. */
static inline u64 app_open_drag(u64 offset, int w, int h, const char *title) {
    u64 id;
    return app_open_as(offset, w, h, OPEN_DRAG, title, &id);
}

/* Another window (or a first): its number, or -1 if the display refused it. Each window
   needs pixels of its own in the spare run, at offsets that do not overlap. */
static inline long app_window_at(u64 offset, int w, int h, const char *title) {
    u64 id;
    return app_open_id(offset, w, h, title, &id) == OK ? (long)id : -1;
}

/* Close window `id` of this program: it goes at once. OK if it did; not if this program
   has no window of that number (it closed it already, or heard its EV_CLOSE). */
static inline u64 app_close(u64 id) {
    struct res r = sys(SYS_CALL, ENDPOINT, OP_CLOSE, id, 0, 0);
    return r.status == OK && r.x[1] == 0 ? OK : BAD_ARG;
}

/* If the program from the card file `name` already has a window, ask the display to bring
   its windows to the front, and say so: one copy of a program is enough. The name goes in two
   message words, eight bytes each (ASCII never sets a word's top bit, which messages drop). */
static inline int app_raise(const char *name) {
    u64 w[2] = {0, 0};
    for (int i = 0; i < 15 && name[i]; i++) w[i / 8] |= (u64)(unsigned char)name[i] << (8 * (i % 8));
    struct res r = sys(SYS_CALL, ENDPOINT, OP_RAISE, w[0], w[1], 0);
    return r.status == OK && r.x[1] == 0;
}

/* A launcher (the shell, Apps) calls this after it finds an open slot not running and just
   before it starts a program there. The display forgets the windows of every stopped
   program before it answers any call, so by the time the slot starts again the display
   holds nothing of its last run: not its window (whose pixels the start takes back), not a
   call it held for it (whose reply slot the start frees, for the next caller to take). An
   OP_RAISE with no name asks nothing else. */
static inline void app_before_start(void) { sys(SYS_CALL, ENDPOINT, OP_RAISE, 0, 0, 0); }

/* The display holds at most 7 waiting programs' calls (the kernel gives it 8 reply slots,
   and it keeps one free). With more programs waiting, it answers the one that has waited
   longest with no event (EV_NONE), and answers again at once, with no event, while that
   program has none and the slots are still taken: a program that waits must then ask again
   only after a moment, as app_wait does, or it and the display spin. A program with no
   window hears EV_NONE at once. */
#define WAIT_AGAIN_MS 100

/* The event in a WAIT or POLL answer. */
static inline struct event app_event(struct res e) {
    struct event ev = {e.status == OK ? e.x[1] & ((1u << EV_WIN) - 1) : EV_NONE, e.x[2], e.x[3],
                       e.status == OK ? e.x[1] >> EV_WIN : 0};
    return ev;
}

/* Wait for the next event, for any of the app's windows (never EV_NONE). `dirty`: which
   windows the app redrew since it last asked, a bit per window number (1: its first, all
   an app with one window has). */
static inline struct event app_wait(int dirty) {
    for (;;) {
        struct res e = sys(SYS_CALL, ENDPOINT, OP_WAIT, (u64)dirty, 0, 0);
        if (e.status == OK && e.x[1] != EV_NONE) return app_event(e);
        dirty = 0;               /* the display drew it when it took the call */
        sleep_ms(WAIT_AGAIN_MS);
    }
}

/* The next event if there is one, EV_NONE if not: never blocks. For a program that keeps
   time itself (with sleep) and must still hear the close button. */
static inline struct event app_poll(int dirty) {
    return app_event(sys(SYS_CALL, ENDPOINT, OP_POLL, (u64)dirty, 0, 0));
}

/* The time zone the display server keeps (zone.h): minutes east of UTC. Anyone may ask; only
   Settings may change it. The answer comes biased by 12 hours: a message word is never
   negative. UTC if the display does not answer. */
static inline long app_zone(void) {
    struct res r = sys(SYS_CALL, ENDPOINT, OP_ZONE, 0, 0, 0);
    long m = r.status == OK && r.x[1] == 0 && r.x[2] <= 26 * 60 ? (long)r.x[2] - 12 * 60 : 0;
    return m % 15 ? 0 : m;
}

/* The background the display shows (SET_BACKGROUND's number: 0 Indigo, 1 Graphite, 2 Dawn,
   user/prefs.h), which comes in the same answer as the zone. Anyone may ask; only Settings
   may change it. 0 if the display does not answer. */
static inline u64 app_background(void) {
    struct res r = sys(SYS_CALL, ENDPOINT, OP_ZONE, 0, 0, 0);
    return r.status == OK && r.x[1] == 0 && r.x[3] < 16 ? r.x[3] : 0;
}

/* Copy and paste. The display server keeps what was copied: up to CLIP_MAX bytes of text,
   printable ASCII and line breaks. Text moves between programs only by the user's hand:

   - EV_COPY: the user pressed Ctrl+C (or chose Edit, Copy) with this window (event.win) in front. Answer
     with app_copy() at once. The display takes a copy only from the window it asked, once,
     within COPY_MS of asking; OP_COPY at any other time is refused.
   - event.b is 1 if it was the keys, 0 if it was the menu: a terminal takes the keys as its own Ctrl-C.
   - EV_COPY with a = COPY_CUT: the user pressed Ctrl+X (or Edit, Cut). Answer as for a copy,
     and then, if app_copy() said OK, delete what was sent (the selection) yourself: the
     display never deletes anything. A program that does not look at `a` copies and deletes
     nothing, which is always safe.
   - EV_PASTE: the user pressed Ctrl+V (or Edit, Paste) with this window in front. The text
     comes as a run of EV_PASTE events, up to 16 bytes each in a and b (paste_text() takes
     them out); one with fewer than 16 bytes is the last.

   There is no request that reads what was copied: a program sees it only when the user
   pastes into its window. */
#define CLIP_MAX 4096
#define COPY_MS 2000
#define COPY_CUT 1          /* EV_COPY's a: the user cut */

/* Answer EV_COPY: send the display `n` bytes of text, 16 to a call (bytes 1 to 127 only; the
   display keeps printable ASCII and line breaks). A call with fewer than 16 bytes, or the
   one that reaches CLIP_MAX, ends the copy. OK if the display took it. */
static inline u64 app_copy(const char *text, u64 n) {
    u64 i = 0, sent = 0;
    for (;;) {
        u64 w[2] = {0, 0};
        int k = 0;
        while (k < 16 && i < n && sent < CLIP_MAX) {
            unsigned char c = (unsigned char)text[i++];
            if (c == 0 || c > 127) continue;
            w[k / 8] |= (u64)c << (8 * (k % 8));
            k++;
            sent++;
        }
        struct res r = sys(SYS_CALL, ENDPOINT, OP_COPY, w[0], w[1], 0);
        if (r.status != OK || r.x[1] != 0) return BAD_ARG;
        if (k < 16 || sent == CLIP_MAX) return OK;
    }
}

/* The text an EV_PASTE event carries, into out: how many bytes (fewer than 16: the last). */
static inline int paste_text(struct event e, char out[16]) {
    int n = 0;
    for (int k = 0; k < 16; k++) {
        char c = (char)(((k < 8 ? e.a : e.b) >> (8 * (k % 8))) & 0x7f);
        if (!c) break;
        out[n++] = c;
    }
    return n;
}

/* Opening a file from Files, by hand only. Files, and no other program, asks the display to
   have a file opened in the program for it (OP_OPEN_WITH), or a program on the card started,
   and only right after the user pressed Return or double-clicked in Files' window, with that
   window in front (user/display.c says how it checks). What to open does not fit in a
   message's two words (a path has up to FS_PATH_MAX bytes), so it comes in one page Files
   lends the display read-only for the call, as a window's pixels are lent: the program's
   name at OPEN_WITH_PROG (up to 15 bytes and a 0), the file's path at OPEN_WITH_PATH (up to
   OPEN_WITH_PATH_MAX bytes and a 0; empty to start the program alone), printable ASCII. The
   display copies both out and lets the page go before it answers: 0, passed to Apps; 1,
   refused; 2, Apps is busy. Apps, which starts programs, hears it as EV_LAUNCH "@open",
   and asks for the name with OP_PENDING (x1 = 1: a file comes with it), then for the path,
   16 bytes a call, with OP_PENDING w1 = 1, 2, ... (only Apps gets an answer). */
#define OPEN_WITH_PROG 0
#define OPEN_WITH_PATH 16
#define OPEN_WITH_PATH_MAX 200     /* FS_PATH_MAX (user/fs.h) */
#define OPEN_WITH_MS 2000          /* how soon after the key or the click Files must ask */

/* What the display knows of the program in open slot `slot` (10 to 15), for Apps' Running
   view; only Apps gets an answer (user/display.c, PROGRAM). The card file its windows came
   from into name ("" if none lent one, or it has no window), how many windows it has into
   *windows, and how many milliseconds the oldest has been open into *age. OK, or not if the
   display refused. */
static inline u64 app_program(u64 slot, char name[16], u64 *windows, u64 *age) {
    struct res n = sys(SYS_CALL, ENDPOINT, OP_PROGRAM, slot, 0, 0);
    struct res w = sys(SYS_CALL, ENDPOINT, OP_PROGRAM, slot, 1, 0);
    int ok = n.status == OK && n.x[1] == 0 && w.status == OK && w.x[1] == 0;
    for (int i = 0; i < 16; i++) name[i] = ok && i < 15 ? (char)((i < 8 ? n.x[2] : n.x[3]) >> (8 * (i % 8))) : 0;
    *windows = ok ? w.x[2] : 0;
    *age = ok ? w.x[3] : 0;
    return ok ? OK : BAD_ARG;
}

/* A slot's name, as the manifest orders them ("": slot 5, which holds nothing). */
static inline const char *slot_name(u64 k) {
    static const char *const names[NSLOTS] = {"Process server", "Display server", "Test: mallory", "Test: carol",
                                              "Input driver", "", "Settings", "Security",
                                              "File server", "Files", "Open slot 10", "Open slot 11",
                                              "Open slot 12", "Open slot 13", "Open slot 14", "Open slot 15",
                                              "Apps"};
    return k < NSLOTS ? names[k] : "?";
}
