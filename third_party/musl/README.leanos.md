# musl 1.2.5, in part

From <https://musl.libc.org/releases/musl-1.2.5.tar.gz>, fetched as Debian's
`musl_1.2.5.orig.tar.gz` (SHA-256 `a9a118bbe84d8764da0ea0d28b3ab3fae8477fc7e4085d90102b8596fc7c75e4`),
under the MIT license ([COPYRIGHT](COPYRIGHT)). Unchanged: the headers, and the parts of the source
that programs here can use, for AArch64 alone. There are no threads, processes
or dynamic loading behind it; `src/network` is there, but `getaddrinfo` and `gethostbyname`
are the ones in user/posix/leanos.c. [tools/mkmusl.sh](../../tools/mkmusl.sh) builds it, and
[user/posix/leanos.c](../../user/posix/leanos.c) answers its system calls.
