/* In place of musl's arch/aarch64/syscall_arch.h: what musl asks Linux with an svc, it asks
   user/posix/leanos.c with a call. (No VDSO_USEFUL: there is no Linux vDSO.) */
#define __SYSCALL_LL_E(x) (x)
#define __SYSCALL_LL_O(x) (x)

__attribute__((__visibility__("hidden"))) long __leanos_syscall(long n, long a, long b, long c, long d, long e, long f);

static inline long __syscall0(long n) { return __leanos_syscall(n, 0, 0, 0, 0, 0, 0); }
static inline long __syscall1(long n, long a) { return __leanos_syscall(n, a, 0, 0, 0, 0, 0); }
static inline long __syscall2(long n, long a, long b) { return __leanos_syscall(n, a, b, 0, 0, 0, 0); }
static inline long __syscall3(long n, long a, long b, long c) { return __leanos_syscall(n, a, b, c, 0, 0, 0); }
static inline long __syscall4(long n, long a, long b, long c, long d) { return __leanos_syscall(n, a, b, c, d, 0, 0); }
static inline long __syscall5(long n, long a, long b, long c, long d, long e) { return __leanos_syscall(n, a, b, c, d, e, 0); }
static inline long __syscall6(long n, long a, long b, long c, long d, long e, long f) { return __leanos_syscall(n, a, b, c, d, e, f); }

#define IPC_64 0
