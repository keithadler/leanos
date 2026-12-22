/* https for C programs written for Unix: TLS 1.2 (BearSSL, third_party/bearssl) over a
   connected socket, all of it in the program's own task (user/posix/tls.c). */
#pragma once
#include <stddef.h>
struct tls;
/* The program's folder's list of trusted roots, made by tools/mkroots.py. */
extern const char *const tls_roots_file;
/* Asked now and then while waiting: not 0 to give up. A program may define its own. */
int tls_stop(void);
/* Speak TLS on `fd` to `host`, whose certificate must hold. 0, and why, if not. */
struct tls *tls_open(int fd, const char *host, const char **why);
/* As read and write: bytes, 0 at the other side's goodbye, -1 for an error or a cut
   connection, -2 if tls_stop said so. */
long tls_read(struct tls *t, void *b, size_t n);
long tls_write(struct tls *t, const void *b, size_t n);
/* Does not close `fd`, and says nothing on it: it may be closed already. */
void tls_free(struct tls *t);
