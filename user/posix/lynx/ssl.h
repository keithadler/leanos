/* What Lynx uses of an SSL library, for its HTTLS.h; user/posix/lynx/port.c has it, over
   user/posix/tls.h. Lynx's own HTTLS.c, written for OpenSSL and GnuTLS, is not built. */
#pragma once
typedef struct tls SSL;
typedef struct ssl_ctx SSL_CTX;                 /* only named, in HTNews.h */
int SSL_read(SSL *s, void *b, int n);
int SSL_write(SSL *s, const void *b, int n);
void SSL_free(SSL *s);
#define ERR_get_error() 0UL                     /* each failure was shown as it happened */
#define ERR_error_string(e, b) ""
