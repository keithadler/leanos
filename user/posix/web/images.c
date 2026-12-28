/* Upstream stb_image v2.34, commit 21866938dc8288aec83f31bb02e655a0d3847cd7.
   Memory only. No filesystem or SIMD dependencies in the decoder. */
#include <stddef.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

/* musl's large allocations use mmap, which the guest lacks. Reserve part of
   this task's brk before the first malloc. Each decode starts beyond the
   retained pictures. Keep only the decoded pixels when it finishes. */
#define POOL (1792 * 1024)
static unsigned char *pool;
static size_t used, retained;
void images_init(void) {
    long start = syscall(SYS_brk,0);
    if (start > 0 && syscall(SYS_brk,start+POOL) == start+POOL) pool = (unsigned char *)start;
}
void images_reset(void) { used = retained = 0; }
static void *reserve(size_t n) {
    if (!pool || n > POOL-used) return NULL;
    void *out = pool+used;
    used += (n+15) & ~(size_t)15;
    return out;
}
static void *grow(void *ptr, size_t old, size_t n) {
    void *out = reserve(n);
    if (ptr && out) memcpy(out,ptr,old < n ? old : n);
    return out;
}
#define STBI_MALLOC(n) reserve(n)
#define STBI_REALLOC_SIZED(p,o,n) grow(p,o,n)
#define STBI_FREE(p) ((void)(p))

#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_THREAD_LOCALS
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_MAX_DIMENSIONS 1024
#define STBI_NO_ASSERT
#define STB_IMAGE_IMPLEMENTATION
#include "../../../third_party/stb/stb_image.h"

unsigned char *decode(const unsigned char *src,int len,int *w,int *h) {
    used = retained;
    int channels;
    unsigned char *out = stbi_load_from_memory(src,len,w,h,&channels,4);
    if (!out) return NULL;
    size_t size = (size_t)*w * *h * 4;
    memmove(pool+retained,out,size);
    out = pool+retained;
    retained += (size+15) & ~(size_t)15;
    return out;
}
