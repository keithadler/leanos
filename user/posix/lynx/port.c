/* Lynx on leanos: its https (its HTTLS.h, over user/posix/tls.h), and the user database Unix
   has and leanos does not. */
#include <HTUtils.h>
#include <HTAlert.h>
#include <HTParse.h>
#include <HTTLS.h>
#include <LYUtils.h>
#include <pwd.h>
#include <unistd.h>
#include "tls.h"

const char *const tls_roots_file = "/apps/lynx/roots.bin";
int tls_stop(void) { return HTCheckForInterrupt(); }
void __leanos_log(const char *what, const char *more);

/* Lynx tries again with the old SSL when this fails with "any version". There is none here, so
   that second call is where the reason is shown: it is the last word on the page. */
SSL *HTSSLConnect(int fd, const char *url, int min_version, int max_version) {
    static const char *why;
    char *msg = NULL, *host, *p;
    SSL *s = NULL;
    (void)min_version;
    host = HTParse(url, "", PARSE_HOST);
    if ((p = strrchr(host, '@'))) memmove(host, p + 1, strlen(p + 1) + 1);
    if ((p = strchr(host, ':'))) *p = 0;
    if (max_version == HTTLS_ANY_VERSION) {
        why = "https failed";
        s = tls_open(fd, host, &why);
        if (s) {
            char *whole = HTParse(url, "", PARSE_HOST);
            __leanos_log("https: a certificate that holds: ", whole);
            FREE(whole);
        }
        else close(fd);                         /* which Lynx forgets, and there is one connection to have */
    } else {                                    /* a connection for nothing, too */
        close(fd);
        char *whole = HTParse(url, "", PARSE_HOST);
        HTSprintf0(&msg, "https: %s: %s", whole, why);
        FREE(whole);
        __leanos_log(msg, "");
        HTAlert(msg);
        FREE(msg);
    }
    FREE(host);
    return s;
}
int SSL_read(SSL *s, void *b, int n) {
    long r = tls_read(s, b, (size_t)n);
    return r == -2 ? HT_INTERRUPTED : (int)r;
}
int SSL_write(SSL *s, const void *b, int n) {
    long r = tls_write(s, b, (size_t)n);
    return r == -2 ? HT_INTERRUPTED : (int)r;
}
void SSL_free(SSL *s) {
    tls_free(s);
    __leanos_log("https: done", "");               /* the page is all there, or as much as came */
}

struct passwd *getpwnam(const char *name) { (void)name; return NULL; }
struct passwd *getpwuid(uid_t u) { (void)u; return NULL; }
