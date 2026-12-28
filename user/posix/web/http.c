/* One connection at a time, no credentials, file URLs, cookies or active content. */
#include <ctype.h>
#include <netdb.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>
#include <poll.h>
#include "http.h"
#include "tls.h"

const char *const tls_roots_file = "/apps/web/roots.bin";
struct address { int secure; char host[232], authority[240], port[6], path[URL]; };

static int split(const char *url, struct address *a) {
    a->secure = !strncasecmp(url, "https://", 8);
    if (!a->secure && strncasecmp(url, "http://", 7)) return 0;
    for (const unsigned char *p = (const unsigned char *)url; *p; p++)
        if (*p <= 32 || *p >= 127 || *p == '\\') return 0;
    const char *start = url + 7 + a->secure;
    size_t len = strcspn(start, "/?#");
    if (!len || len >= sizeof a->authority) return 0;
    memcpy(a->authority, start, len);
    a->authority[len] = 0;
    size_t n = strcspn(a->authority, ":");
    if (!n || n >= sizeof a->host || strspn(a->authority,
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != n) return 0;
    memcpy(a->host, start, n);
    a->host[n] = 0;
    const char *port = n < len ? a->authority + n + 1 : a->secure ? "443" : "80";
    if (!*port || strlen(port) > 5 || port[strspn(port, "0123456789")] || !atoi(port) || atoi(port) > 65535) return 0;
    strcpy(a->port, port);
    start += len;
    return snprintf(a->path, URL, "%s%.*s", *start == '/' ? "" : "/", (int)strcspn(start, "#"), start) < URL;
}

/* Join a link to the final URL after redirects. Reject non-web schemes. */
int resolve(const char *base, const char *ref, char out[URL]) {
    struct address a;
    if (!*ref || strlen(ref) >= URL || !split(base, &a)) return 0;
    const char *scheme = a.secure ? "https:" : "http:";
    if (ref[strcspn(ref, ":/?#")] == ':') {
        if (!split(ref, &a)) return 0;
        strcpy(out, ref);
        return 1;
    }
    if (!strncmp(ref, "//", 2)) return snprintf(out, URL, "%s%s", scheme, ref) < URL;
    if (*ref == '/') a.path[0] = 0;
    else if (*ref != '#') {
        a.path[strcspn(a.path, "?")] = 0;
        if (*ref != '?') {
            strrchr(a.path, '/')[1] = 0;
            while (!strncmp(ref, "../", 3) || !strncmp(ref, "./", 2)) {
                if (ref[1] == '.' && strlen(a.path) > 1) {
                    a.path[strlen(a.path)-1] = 0;
                    strrchr(a.path, '/')[1] = 0;
                }
                ref += ref[1] == '.' ? 3 : 2;
            }
        }
    }
    return snprintf(out, URL, "%s//%s%s%s", scheme, a.authority, a.path, ref) < URL;
}

static int unchunk(unsigned char *p, int n) {
    int off = 0, used = 0;
    while (off < n) {
        char *line = (char *)p + off, *end;
        unsigned long size = strtoul(line, &end, 16);
        if (end == line || (*end != ';' && *end != '\r') || size > CAP) return -1;
        char *cr = strstr(end, "\r\n");
        if (!cr) return -1;
        off = (int)(cr + 2 - (char *)p);
        if (!size) return used;
        if (n - off < (int)size + 2 || memcmp(p + off + size, "\r\n", 2)) return -1;
        memmove(p + used, p + off, size);
        used += (int)size;
        off += (int)size + 2;
    }
    return -1;
}

static const char *receive(struct response *r, int fd, struct tls *t, char location[URL]) {
    int n = 0, body = 0, length = -1, chunks = 0;
    char *data = (char *)r->bytes;
    r->type[0] = location[0] = 0;
    while (!body || length < 0 || n - body < length) {
        if (n == CAP) return "Page exceeds the 384 KiB limit";
        if (tls_stop()) return "Stopped";
        if (!t) {
            struct pollfd p = {fd, POLLIN, 0};
            int i = 0;
            while (!poll(&p, 1, 150)) {
                if (tls_stop()) return "Stopped";
                if (++i == 100) return "Server timed out";
            }
        }
        long got = t ? tls_read(t, data+n, CAP-n) : read(fd, data+n, CAP-n);
        if (got < 0) return "Connection interrupted";
        if (!got) break;
        n += (int)got;
        data[n] = 0;
        if (body) continue;
        char *end = strstr(data, "\r\n\r\n");
        if (!end) { if (n > 16384) return "Headers too large"; continue; }
        body = (int)(end - data) + 4;
        *end = 0;
        if (sscanf(data, "HTTP/%*s %3d", &r->status) != 1) return "Invalid HTTP response";
        char *save = NULL, *line = strtok_r(data, "\r\n", &save);
        while (line && (line = strtok_r(NULL, "\r\n", &save))) {
            char *v = strchr(line, ':');
            if (!v) continue;
            *v++ = 0;
            v += strspn(v, " \t");
            if (!strcasecmp(line, "Location") && strlen(v) < URL) strcpy(location, v);
            if (!strcasecmp(line, "Content-Type")) snprintf(r->type, sizeof r->type, "%s", v);
            if (!strcasecmp(line, "Content-Encoding") && strcasecmp(v, "identity")) return "Compressed response unsupported";
            if (!strcasecmp(line, "Transfer-Encoding")) chunks = !strcasecmp(v, "chunked");
            if (!strcasecmp(line, "Content-Length")) {
                char *tail;
                unsigned long k = strtoul(v, &tail, 10);
                if (tail == v || *tail || k > CAP) return "Invalid or oversized page";
                length = (int)k;
            }
        }
        if (chunks) length = -1;
        if (*location && r->status >= 300 && r->status < 400) return NULL;
        *location = 0;
    }
    if (!body || n - body < length) return "Incomplete page";
    r->len = chunks ? unchunk(r->bytes + body, n-body) : length < 0 ? n-body : length;
    if (r->len < 0) return "Invalid chunked response";
    memmove(data, data + body, r->len);
    data[r->len] = 0;
    return NULL;
}

const char *fetch(struct response *r, const char *url, int image) {
    struct address a, origin;
    if (strlen(url) >= URL || !split(url, &origin)) return "Use an HTTP or HTTPS address";
    strcpy(r->url, url);
    for (int i = 0; i < 6; i++) {
        if (!split(r->url, &a)) return "Invalid address";
        if (origin.secure && !a.secure) return "Refused HTTPS downgrade";
        if (image && (a.secure != origin.secure || strcasecmp(origin.authority, a.authority))) return "External image";
        origin.secure = a.secure;
        struct addrinfo *info;
        if (getaddrinfo(a.host, a.port, NULL, &info)) return "Unknown host";
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        int ok = fd >= 0 && !connect(fd, info->ai_addr, info->ai_addrlen);
        int why = errno;
        freeaddrinfo(info);
        if (!ok) {
            if (fd >= 0) close(fd);
            return why == EACCES ? "Network permission denied" : "Cannot connect to this host";
        }
        const char *error = NULL;
        struct tls *t = a.secure ? tls_open(fd, a.host, &error) : NULL;
        if (a.secure && !t) { close(fd); return error ? error : "TLS failed"; }
        char request[1400], location[URL], next[URL];
        int size = snprintf(request, sizeof request, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: LeanOS-Web/1.0\r\n"
            "Accept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n", a.path, a.authority);
        long sent = t ? tls_write(t, request, size) : write(fd, request, size);
        error = sent == size ? receive(r, fd, t, location) : "Request failed";
        if (t) tls_free(t);
        close(fd);
        if (error || !*location) return error;
        if (!resolve(r->url, location, next)) return "Invalid redirect";
        strcpy(r->url, next);
    }
    return "Too many redirects";
}
