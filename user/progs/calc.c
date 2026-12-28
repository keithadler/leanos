/* A desktop calculator. Decimal fixed point, nine whole and six fractional
   digits. Operations are immediate, like a four-function pocket calculator. */
#include "../ui.h"

#define W 320
#define H 408
#define UNIT 1000000L
#define LIMIT (1000000000L * UNIT)
struct calc {
    long value, left;
    int op, fresh, places;
    const char *error;
    struct line trail;
};

static long magnitude(long x) { return x < 0 ? -x : x; }

static void number(struct line *l, long v, int places) {
    if (v < 0) put_s(l, "-");
    long n = magnitude(v);
    put_dec(l, (u64)(n / UNIT));
    n %= UNIT;
    if (places < 0 && !n) return;
    put_s(l, ".");
    for (long d = UNIT / 10; d && (n || places > 0); d /= 10, places--) {
        l->b[l->n++] = (char)('0' + n / d);
        n %= d;
    }
}

/* Split products at the decimal point, and divide one decimal digit at a
   time. Even the largest accepted operands fit in signed 64-bit intermediates. */
static long result(struct calc *c) {
    long a = magnitude(c->left), b = magnitude(c->value), v;
    if (c->op == '+') return c->left + c->value;
    if (c->op == '-') return c->left - c->value;
    if (c->op == '*') {
        if (b && a / UNIT > LIMIT / b) return LIMIT;
        v = (a / UNIT) * b + (a % UNIT) * (b / UNIT)
            + ((a % UNIT) * (b % UNIT) + UNIT / 2) / UNIT;
    } else {
        if (!b) { c->error = "Cannot divide by zero"; return 0; }
        v = a / b;
        if (v >= LIMIT / UNIT) return LIMIT;
        a %= b;
        for (int i = 0; i < 6; i++) {
            a *= 10;
            v = v * 10 + a / b;
            a %= b;
        }
        if (a * 2 >= b) v++;
    }
    return (c->left < 0) != (c->value < 0) ? -v : v;
}

static void reset(struct calc *c) {
    c->left = c->value = c->op = c->fresh = 0;
    c->places = -1;
    c->error = 0;
    c->trail.n = 0;
}

static void press(struct calc *c, int k) {
    if (k == 'C' || k == 'c' || k == 27) { reset(c); return; }
    if (k == '\n' || k == '\r') k = '=';
    if (k == 'x' || k == 'X') k = '*';
    if ((k >= '0' && k <= '9') || k == '.') {
        if (c->error || (c->fresh && !c->op)) reset(c);
        if (c->fresh) { c->value = 0; c->places = -1; c->fresh = 0; }
        if (k == '.') { if (c->places < 0) c->places = 0; return; }
        long d = k - '0', v = magnitude(c->value);
        if (c->places < 0) {
            if (v >= LIMIT / 10) return;
            v = v * 10 + d * UNIT;
        } else {
            if (c->places == 6) return;
            long scale = UNIT;
            c->places++;
            for (int i = 0; i < c->places; i++) scale /= 10;
            v += d * scale;
        }
        c->value = c->value < 0 ? -v : v;
        return;
    }
    if (c->error) return;
    if (k == 8 || k == 127) {
        if (c->fresh) return;
        if (c->places < 0) c->value = c->value / (10 * UNIT) * UNIT;
        else if (c->places-- > 0) {
            long scale = UNIT;
            for (int i = 0; i < c->places; i++) scale /= 10;
            c->value = c->value / scale * scale;
        }
        return;
    }
    if (k == '%' || k == '~') {
        if (c->fresh && c->op) return;
        c->value = k == '~' ? -c->value : (c->value + (c->value < 0 ? -50 : 50)) / 100;
        c->places = -1;
        if (!c->op) { c->trail.n = 0; c->fresh = 1; }
        return;
    }
    if (k != '=' && k != '+' && k != '-' && k != '*' && k != '/') return;
    if (k == '=' && (!c->op || c->fresh)) return;
    if (c->op && !c->fresh) {
        number(&c->trail, c->value, -1);
        put_s(&c->trail, " =");
        c->value = result(c);
        if (magnitude(c->value) >= LIMIT) c->error = "Result too large";
        if (c->error) return;
    }
    c->op = k == '=' ? 0 : k;
    if (c->op) {
        c->left = c->value;
        c->trail.n = 0;
        number(&c->trail, c->left, -1);
        char op[] = {' ', (char)k, ' ', 0};
        put_s(&c->trail, op);
    }
    c->fresh = 1;
    c->places = -1;
}

static const char keys[] = "C~%/789*456-123+0.\b=";
static void draw(struct surface *s, struct ui *u, struct calc *c, struct line *out) {
    fill(s, 0, 0, W, H, 0x141b2b);
    out->n = 0;
    if (c->error) put_s(out, c->error);
    else number(out, c->value, c->places);
    out->b[out->n] = c->trail.b[c->trail.n] = 0;
    font_text(s, &u->small_bold, 296 - font_width(&u->small_bold, c->trail.b), 30, c->trail.b, 0x97afcd);
    struct font *f = &u->huge;
    if (font_width(f, out->b) > 280) f = &u->title;
    if (font_width(f, out->b) > 280) f = &u->medium;
    font_text(s, f, 298 - font_width(f, out->b), 80, out->b, c->error ? 0xff9e97 : 0xffffff);
    for (int i = 0; i < 20; i++) {
        int x = 16 + i % 4 * 74, y = 106 + i / 4 * 58;
        int op = i % 4 == 3, accent = i == 19 || (op && c->fresh && keys[i] == c->op);
        unsigned bg = accent ? 0x6ce3cb : op ? 0x264450 : i < 3 ? 0x35425c : 0x222d44;
        round_rect(s, x, y, 66, 50, 12, bg, 255);
        char one[] = {keys[i], 0};
        const char *label = i == 0 ? "AC" : i == 1 ? "+/-" : i == 7 ? "x" : i == 18 ? "Del" : one;
        f = i < 3 || i == 18 ? &u->bold : &u->title;
        font_text(s, f, x + (66 - font_width(f, label)) / 2, y + (f == &u->bold ? 30 : 34),
                  label, accent ? 0x142b36 : op ? 0x89f5df : 0xf3f6ff);
    }
}

__attribute__((section(".text.start"))) void _start(void) {
    struct calc c;
    struct ui ui;
    struct line out;
    reset(&c);
    ui_load(&ui, app_assets());
    struct surface s = app_surface(W, H);
    draw(&s, &ui, &c, &out);
    if (app_open(W, H, "Calc") != OK) exit_task();
    int dirty = 0;
    for (;;) {
        struct event e = app_wait(dirty);
        dirty = 0;
        if (e.kind == EV_CLOSE) exit_task();
        if (e.kind == EV_COPY && !c.error) { app_copy(out.b, out.n); continue; }
        if (e.kind == EV_KEY) press(&c, (int)e.a);
        else if (e.kind == EV_DOWN && e.a >= 16 && e.b >= 106) {
            int x = (int)e.a - 16, y = (int)e.b - 106;
            if (x >= 296 || y >= 290 || x % 74 >= 66 || y % 58 >= 50) continue;
            press(&c, keys[y / 58 * 4 + x / 74]);
        } else continue;
        draw(&s, &ui, &c, &out);
        dirty = 1;
    }
}
