/* Web owns the POSIX window's pixel pages directly. No terminal or host browser.
   Keep the current document and four same-origin images, not a tree of scripts,
   styles or frames. Layout generates only the current viewport's hit boxes. */
#define memset web_memset
#define memcpy web_memcpy
#include "../../ui.h"
#undef memset
#undef memcpy
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "http.h"

void __leanos_log(const char *, const char *);
unsigned char *decode(const unsigned char *,int,int *,int *);
void images_init(void);
void images_reset(void);
enum { WIDTH = 576, HEIGHT = 392, TOP = 50, BOTTOM = 365, LEFT = 26, RIGHT = 548,
       BLUE = 0x2258c4, INK = 0x192944, DIM = 0x566983, HISTORY = 16, PICS = 4 };
static struct surface win;
static struct ui ui;
static struct response page, asset;
static char address[URL], history[HISTORY][URL], status[160];
static int current, last, edit, select_all, scroll, maximum, stopped, home, failed;
static struct image { unsigned char *data; int w, h; } pics[PICS];
static struct hit { int x,y,w,h; const char *tag; } hits[200];
static int nhit;

int tls_stop(void) {
    struct event e = app_poll(0);
    if (e.kind == EV_CLOSE) { __leanos_log("closed",""); exit_task(); }
    if (e.kind == EV_KEY && e.a == 27) stopped = 1;
    return stopped;
}

static void label(struct font *f, int x, int y, const char *s, unsigned color) {
    font_text(&win, f, x, y, s, color);
}

static void chrome(void) {
    clip_all(&win);
    fill(&win, 0, 0, WIDTH, TOP, 0xeaf0f9);
    fill(&win, 0, TOP-1, WIDTH, 1, 0xd6dfef);
    for (int i = 0; i < 2; i++) {
        int x = 14 + i * 40, dx = i ? -6 : 6;
        unsigned c = (i ? current < last : current > 0) ? INK : 0xa3b0c5;
        thick_line(&win,x*16,24*16,(x+dx)*16,18*16,2,c);
        thick_line(&win,x*16,24*16,(x+dx)*16,30*16,2,c);
    }
    label(&ui.small_bold, 68,29,"Home",INK);
    round_rect(&win,114,8,369,33,10,edit ? BLUE : 0xd1dced,255);
    round_rect(&win,115,9,367,31,9,0xffffff,255);
    const char *visible = address;
    if (edit && !select_all) while (font_width(&ui.body, visible) > 343) visible++;
    if (select_all) round_rect(&win,122,13,353,23,4,0xd9e8ff,255);
    clip_to(&win,124,10,349,30);
    int x = font_text(&win,&ui.body,125,30,*visible || edit ? visible : "Enter a web address", *visible ? INK : DIM);
    if (edit && !select_all) fill(&win,x+1,16,1,18,BLUE);
    clip_all(&win);
    round_rect(&win,490,8,76,33,10,BLUE,255);
    label(&ui.bold,edit || home ? 516 : 502,30,edit || home ? "Go" : "Reload",0xffffff);
    fill(&win,0,BOTTOM,WIDTH,HEIGHT-BOTTOM,0xf1f5fb);
    label(&ui.small,14,383,status,DIM);
    if (maximum) {
        int h = (BOTTOM-TOP)*(BOTTOM-TOP)/(maximum + BOTTOM-TOP);
        if (h < 18) h = 18;
        round_rect(&win,568,TOP + (int)((long)(BOTTOM-TOP-h)*scroll/maximum),5,h,2,0xb4c3d9,255);
    }
}

static const char *const sites[] = {"https://example.org/", "https://www.iana.org/domains/example",
                                    "https://news.ycombinator.com/", "https://www.rfc-editor.org/"};
static void start_page(void) {
    static const char *const names[] = {"Example Domain","IANA","Hacker News","RFC Editor"};
    static const unsigned colors[] = {0x2356c6,0x117968,0xc75b26,0x6750ba};
    gradient(&win,0,TOP,WIDTH,315,0xeef4ff,0xffffff);
    round_rect(&win,24,72,528,107,18,0x172f58,255);
    label(&ui.small_bold,46,102,"LEANOS   /   WEB",0x8edcd6);
    label(&ui.title,46,140,"Where to next?",0xffffff);
    for (int i=0;i<4;i++) ring(&win,460,125,18+9*i,2,0x649fda);
    thick_line(&win,406*16,138*16,516*16,109*16,3,0x83ecdf);
    round_rect(&win,488,109,12,12,6,0x83ecdf,255);
    label(&ui.bold,26,212,"Quick links",INK);
    for (int i=0;i<4;i++) {
        int x = 24 + (i%2)*269, y = 227 + (i/2)*60;
        round_rect(&win,x,y,259,50,12,0xeaf0fa,255);
        round_rect(&win,x+10,y+9,32,32,9,colors[i],255);
        char initial[] = {names[i][0],0};
        label(&ui.bold,x+20,y+30,initial,0xffffff);
        label(&ui.bold,x+54,y+30,names[i],INK);
        label(&ui.medium,x+233,y+30,">",DIM);
    }
}

/* Tokenize a single tag, respecting quotes. Values are copied only if complete. */
static const char *tag_end(const char *p) {
    int quote = 0;
    for (; *p; p++) {
        if (quote) { if (*p == quote) quote = 0; }
        else if (*p == '"' || *p == 39) quote = *p;
        else if (*p == '>') break;
    }
    return p;
}

static int attr(const char *p, const char *key, char out[URL]) {
    const char *end = tag_end(p);
    while (p < end) {
        while (p < end && isspace((unsigned char)*p)) p++;
        const char *start = p;
        while (p < end && *p != '=' && !isspace((unsigned char)*p)) p++;
        int match = (size_t)(p-start) == strlen(key) && !strncasecmp(start,key,p-start);
        while (p < end && isspace((unsigned char)*p)) p++;
        if (p == end || *p != '=') continue;
        p++;
        while (p < end && isspace((unsigned char)*p)) p++;
        int quote = (*p == '"' || *p == 39) ? *p++ : 0;
        start = p;
        while (p < end && (quote ? *p != quote : !isspace((unsigned char)*p))) p++;
        if (match && p > start && p-start < URL) {
            int n = 0;
            while (start < p) {
                if (p-start >= 5 && !memcmp(start,"&amp;",5)) { out[n++] = '&'; start+=5; }
                else out[n++] = *start++;
            }
            out[n] = 0;
            return 1;
        }
        if (p < end) p++;
    }
    return 0;
}

static void picture(struct image *pic, const char *attrs) {
    char src[URL], target[URL];
    if (!attr(attrs,"src",src) || !resolve(page.url,src,target)) return;
    size_t origin = (size_t)(strstr(page.url,"://") - page.url) + 3;
    origin += strcspn(page.url+origin,"/?#");
    if (strncasecmp(target,page.url,origin) || target[origin] != '/') return;
    if (fetch(&asset,target,1) || asset.status != 200) return;
    pic->data = decode(asset.bytes,asset.len,&pic->w,&pic->h);
    if (pic->data) __leanos_log("image decoded", "");
}

static void hit(const char *link,int x,int y,int w,int h) {
    if (link && nhit < 200 && y < BOTTOM && y+h > TOP)
        hits[nhit++] = (struct hit){x,y,w,h,link};
}

static char entity(const char **p) {
    static const struct { const char *name; char c; } map[] = {
        {"amp;",'&'},{"lt;",'<'},{"gt;",'>'},{"quot;",'"'},{"apos;",39},{"#39;",39},
        {"nbsp;",' '},{"mdash;",'-'},{"ndash;",'-'},{"rsquo;",39},{"eacute;",'e'}};
    for (unsigned i=0;i<sizeof map/sizeof *map;i++) {
        size_t n = strlen(map[i].name);
        if (!strncmp(*p,map[i].name,n)) { *p += n; return map[i].c; }
    }
    if (**p == '#') {
        int hex = (*p)[1] == 'x' || (*p)[1] == 'X';
        const char *digits = *p + 1 + hex;
        char *end;
        unsigned long value = strtoul(digits,&end,hex ? 16 : 10);
        if (end != digits && *end == ';') {
            *p = end + 1;
            if (value >= 32 && value < 127) return (char)value;
            if (value == 8217 || value == 8216) return 39;
            if (value == 8211 || value == 8212) return '-';
            return ' ';
        }
    }
    return '&';
}

static void layout(int load) {
    int x = LEFT, y = TOP + 18 - scroll, heading = 0, bold = 0, pre = 0, image = 0, space = 0;
    int plain = !strncasecmp(page.type,"text/plain",10);
    const char *link = NULL, *p = (const char *)page.bytes;
    nhit = 0;
    clip_to(&win,0,TOP,WIDTH,BOTTOM-TOP);
    while (*p) {
        int line = heading ? 36 : 23;
        if (*p == '<' && !plain) {
            if (!strncmp(p,"<!--",4)) {
                p = strstr(p+4,"-->");
                if (!p) break;
                p += 3;
                continue;
            }
            p++;
            int close = *p == '/';
            p += close;
            const char *end = tag_end(p), *name = p;
            while (p < end && isalnum((unsigned char)*p)) p++;
            size_t len = (size_t)(p-name);
            const char *attrs = p;
            p = end + !!*end;
#define TAG(t) (len == sizeof(t)-1 && !strncasecmp(name,t,len))
            if (!close && (TAG("title") || TAG("script") || TAG("style") || TAG("svg"))) {
                char stop[16];
                snprintf(stop,sizeof stop,"</%.*s>",(int)len,name);
                p = strcasestr(p,stop);
                if (!p) break;
                p += strlen(stop);
            } else if (TAG("a")) {
                if (!close && x != LEFT) space = 1;
                link = close ? NULL : attrs;
            }
            else if (TAG("b") || TAG("strong")) bold = !close;
            else if (TAG("img") && !close && image < PICS) {
                struct image *pic = &pics[image++];
                if (load && !stopped) picture(pic,attrs);
                char alt[URL];
                if (!pic->data && !attr(attrs,"alt",alt)) continue;
                if (x != LEFT) { x = LEFT; y += line; }
                if (pic->data) {
                    int w = pic->w > RIGHT-LEFT ? RIGHT-LEFT : pic->w, h = pic->h*w/pic->w;
                    for (int j=0; j<h; j++) if (y+j >= TOP && y+j < BOTTOM)
                        for (int i=0; i<w; i++) {
                            unsigned char *q = pic->data + 4*((j*pic->h/h)*pic->w + i*pic->w/w);
                            blend(&win,x+i,y+j,rgb(q[0],q[1],q[2]),q[3]);
                        }
                    hit(link,x,y,w,h);
                    y += h+10;
                } else {
                    label(&ui.small,x,y+16,alt,DIM); y+=22;
                }
            } else if (TAG("br") || TAG("hr") || TAG("p") || TAG("div") || TAG("li") || TAG("tr") ||
                       TAG("pre") || TAG("section") || (len==2 && tolower(*name)=='h' && name[1]>='1' && name[1]<='6')) {
                if (x != LEFT || TAG("br")) y += line;
                x = LEFT;
                if (TAG("p") || TAG("hr") || (len==2 && tolower(*name)=='h')) y += 8;
                if (len==2 && tolower(*name)=='h') heading = !close;
                if (TAG("pre")) pre = !close;
                if (TAG("hr")) { fill(&win,x,y,RIGHT-LEFT,1,0xd9e1eb); y+=9; }
                if (TAG("li") && !close) { round_rect(&win,x,y+10,6,6,3,BLUE,255); x+=16; }
            } else if (TAG("td") || TAG("th")) space = 1;
#undef TAG
            continue;
        }
        if (isspace((unsigned char)*p)) {
            if ((plain || pre) && *p == '\n') { x = LEFT; y += line; }
            space = 1;
            p++;
            continue;
        }
        char word[32];
        int n = 0;
        while (*p && (plain || *p != '<') && !isspace((unsigned char)*p) && n < 27) {
            unsigned char c = *p++;
            if (c == '&' && !plain) c = entity(&p);
            word[n++] = c < 32 ? ' ' : c;
        }
        word[n] = 0;
        struct font *f = heading ? &ui.title : pre ? &ui.mono : bold ? &ui.bold : &ui.body;
        int w = font_width(f,word);
        if (space && x != LEFT) x += 5;
        space = 0;
        if (x+w > RIGHT && x != LEFT) { x=LEFT; y+=line; }
        int baseline = y + (heading ? 26 : 17);
        if (y < BOTTOM && y+line > TOP) {
            label(f,x,baseline,word,link ? BLUE : INK);
            if (link) { fill(&win,x,baseline+3,w,1,0x9ebbef); hit(link,x,y,w,line); }
        }
        x += w;
    }
    maximum = y + scroll + 54 - BOTTOM;
    if (maximum < 0) maximum = 0;
    clip_all(&win);
}

static void draw(int load) {
    fill(&win,0,0,WIDTH,HEIGHT,0xffffff);
    if (home) start_page();
    else if (failed) {
        label(&ui.title,LEFT,130,"Page unavailable",INK);
        label(&ui.body,LEFT,170,status,DIM);
        label(&ui.body,LEFT,214,"Check the address or the network, then choose Reload.",INK);
    } else layout(load);
    chrome();
}

static void visit(const char *url, int push) {
    char next[URL];
    if (*url && !strstr(url,"://")) {
        if (snprintf(next,URL,"https://%s",url) >= URL) return;
    } else snprintf(next,URL,"%s",url);
    if (push && strcmp(history[current],next)) {
        if (current == HISTORY-1) {
            memmove(history,history+1,(HISTORY-1)*URL);
            current--;
        }
        last = ++current;
    }
    strcpy(history[current],next);
    strcpy(address,next);
    edit = select_all = scroll = maximum = nhit = failed = stopped = 0;
    home = !*address;
    images_reset();
    memset(pics,0,sizeof pics);
    if (home) {
        strcpy(status,"Ctrl+L   Enter address        Left / Right   History        Page Up / Down   Scroll");
        draw(0);
        return;
    }
    strcpy(status,"Loading...   Esc to stop");
    fill(&win,0,0,WIDTH,HEIGHT,0xffffff);
    label(&ui.medium,LEFT,114,"Opening page...",DIM);
    chrome();
    if (app_poll(1).kind == EV_CLOSE) exit_task();
    const char *error = fetch(&page,address,0);
    if (!error && *page.type && strncasecmp(page.type,"text/html",9) && strncasecmp(page.type,"text/plain",10)
        && strncasecmp(page.type,"application/xhtml+xml",21)) error = "This content type is not supported";
    if (error) {
        failed = 1;
        snprintf(status,sizeof status,"%s",error);
        __leanos_log("load failed: ",status);
    } else {
        strcpy(address,page.url);
        strcpy(history[current],address);
        snprintf(status,sizeof status,"%s    /    Status %d    /    %d bytes",
                 !strncasecmp(address,"https://",8) ? "HTTPS" : "HTTP",page.status,page.len);
    }
    draw(!failed);
    if (!failed) __leanos_log("rendered ",status);
}

static void input(int k) {
    if (!edit && (k == 'g' || k == 12)) { edit = select_all = 1; return; }
    if (edit) {
        if (k == 27) { edit = select_all = 0; strcpy(address,history[current]); }
        else if (k == 1 || k == 12) select_all = 1;
        else if (k == '\r' || k == '\n') visit(address,1);
        else if (k == 127 || k == 8 || (k >= 33 && k <= 126)) {
            size_t n = select_all ? 0 : strlen(address);
            if (k == 127 || k == 8) { if (n) n--; }
            else if (n < URL-1) address[n++] = (char)k;
            select_all = 0;
            address[n] = 0;
        }
        return;
    }
    if (k == KEY_LEFT && current) { current--; visit(history[current],0); }
    else if (k == KEY_RIGHT && current < last) { current++; visit(history[current],0); }
    else if (k == KEY_HOME) scroll = 0;
    else if (k == KEY_END) scroll = maximum;
    else if (k == KEY_PGDN || k == ' ') scroll += 282;
    else if (k == KEY_PGUP) scroll -= 282;
    else if (k == KEY_DOWN) scroll += 46;
    else if (k == KEY_UP) scroll -= 46;
    else if (k == 'r') visit(history[current],0);
    if (scroll < 0) scroll = 0;
    if (scroll > maximum) scroll = maximum;
}

static void click(int x, int y) {
    if (y < TOP && x >= 110 && x < 487) { edit = select_all = 1; return; }
    if (y < TOP && x >= 487) { visit(address,edit); return; }
    if (edit) input(27);
    if (y < TOP) {
        if (x < 34) input(KEY_LEFT);
        else if (x < 64) input(KEY_RIGHT);
        else visit("",1);
    } else if (home) {
        for (int i=0;i<4;i++) {
            int dx = x-24-(i%2)*269, dy = y-227-(i/2)*60;
            if (dx>=0 && dx<259 && dy>=0 && dy<50) { visit(sites[i],1); return; }
        }
    } else if (x >= WIDTH-14 && maximum) {
        scroll = (int)((long)(y-TOP)*maximum/(BOTTOM-TOP));
        if (scroll > maximum) scroll = maximum;
    } else if (y < BOTTOM) {
        for (int i=0;i<nhit;i++) {
            struct hit h = hits[i];
            if (x<h.x || x>=h.x+h.w || y<h.y || y>=h.y+h.h) continue;
            char ref[URL], dest[URL];
            if (attr(h.tag,"href",ref) && resolve(page.url,ref,dest)) visit(dest,1);
            else strcpy(status,"Unsupported link");
            return;
        }
    }
}

int main(void) {
    /* Same reserved framebuffer and read-only grant as the POSIX terminal.
       The browser never opens stdio as a terminal. */
    _Static_assert(WIDTH*HEIGHT*4 <= 221*4096,"window must fit before .data");
    images_init();
    ui_load(&ui,(const unsigned char *)PAGE(SPARE_PAGE));
    win = surface_of((unsigned *)PAGE(2048+64),WIDTH,HEIGHT);
    visit("",0);
    u64 id;
    if (app_open_cap(8,64,WIDTH,HEIGHT,0,"Web",&id) != OK) exit_task();
    __leanos_log("opened", "");
    for (;;) {
        struct event e = app_wait(1);
        if (e.kind == EV_CLOSE) { __leanos_log("closed",""); exit_task(); }
        if (e.kind == EV_DOWN) click((int)e.a,(int)e.b);
        if (e.kind == EV_KEY) input((int)e.a);
        if (e.kind == EV_COPY) app_copy(address,strlen(address));
        if (e.kind == EV_PASTE && edit) {
            char text[16];
            int n = paste_text(e,text);
            for (int i=0;i<n;i++) if (text[i]>=33 && text[i]<=126) input(text[i]);
        }
        draw(0);
    }
}
