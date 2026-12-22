/* What dash's configure would find out about leanos (third_party/dash). */
#define _GNU_SOURCE 1
#define HAVE_ALIAS_ATTRIBUTE 1
#define HAVE_ALLOCA_H 1
#define HAVE_BSEARCH 1
#define HAVE_DECL_ISBLANK 1
#define HAVE_FACCESSAT 1
#define HAVE_F_DUPFD_CLOEXEC 1
#define HAVE_GETPWNAM 1
#define HAVE_GETRLIMIT 1
#define HAVE_INTTYPES_H 1
#define HAVE_ISALPHA 1
#define HAVE_KILLPG 1
#define HAVE_MEMFD_CREATE 1     /* declared; not used */
#define HAVE_MEMPCPY 1
#define HAVE_MEMRCHR 1
#define HAVE_PATHS_H 1
#define HAVE_STPCPY 1
#define HAVE_STRCHRNUL 1
#define HAVE_STRSIGNAL 1
#define HAVE_STRTOD 1
#define HAVE_STRTOIMAX 1
#define HAVE_STRTOUMAX 1
#define HAVE_ST_MTIM 1
#define HAVE_SYSCONF 1
#define HAVE_TEE 1              /* declared; not used */
#define HAVE_WAIT3 1
#define SIZEOF_INTMAX_T 8
#define SIZEOF_LONG_LONG_INT 8
#define SMALL 1                 /* no libedit: the terminal edits the line (user/posix/leanos.c) */
#define USE_MEMFD_CREATE 0
#define USE_TEE 0
#define WITH_LINENO 1
/* off_t is 64 bits, as musl has it */
#define fstat64 fstat
#define lstat64 lstat
#define stat64 stat
#define glob64_t glob_t
#define glob64 glob
#define globfree64 globfree
#define open64 open
#define readdir64 readdir
#define dirent64 dirent
