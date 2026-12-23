/* Reading a program from an ELF file, in user space: the kernel never parses ELF. The
   loader (the shell) turns the file into the flat image `exec` takes: the bytes of every
   loadable segment at their place in the code run, which user mode sees at 0x80000000.

   A program runs from its code run, which is read and execute only, and keeps its state in
   its data pages (from 0x80010000), as the programs in the kernel image do. So a segment
   may not be writable, must lie inside the code run, and the program must start at the
   start of it. */
#pragma once
#include "lib.h"

#define IMAGE_BASE 0x80000000UL
#define FIRST_MAX (16 * 4096UL)          /* the first code run */
/* A larger program's second part runs at 0x80400000 (capability 7, which the program maps
   itself), and follows the first 64 KiB in the image. */
#define MORE_BASE 0x80400000UL
#define MORE_MAX (496 * 4096UL)
#define IMAGE_MAX (FIRST_MAX + MORE_MAX)

/* Where the shell and Apps make an image: their large run (capability 13), mapped once. */
#define LARGE_RUN 13
#define IMAGE_PAGE 2048
static inline unsigned char *image_room(void) {
    sys2(SYS_MAP, LARGE_RUN, IMAGE_PAGE);
    return (unsigned char *)PAGE(IMAGE_PAGE);
}

/* Where the bytes [va, va + n) of a program go in its image, or -1: in one of its two runs. */
static inline long image_at(u64 va, u64 n) {
    if (va >= IMAGE_BASE && n <= FIRST_MAX && va - IMAGE_BASE <= FIRST_MAX - n) return (long)(va - IMAGE_BASE);
    if (va >= MORE_BASE && n <= MORE_MAX && va - MORE_BASE <= MORE_MAX - n) return (long)(FIRST_MAX + va - MORE_BASE);
    return -1;
}

struct elf64_ehdr {
    unsigned char ident[16];
    unsigned short type, machine;
    unsigned version;
    u64 entry, phoff, shoff;
    unsigned flags;
    unsigned short ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};

struct elf64_phdr {
    unsigned type, flags;
    u64 offset, vaddr, paddr, filesz, memsz, align;
};

enum { PT_LOAD = 1, PF_W = 2, EM_AARCH64 = 183, ET_EXEC = 2 };

/* A program's icon rides in the last four pages of its image, after a marker, with the name
   of the file it came from at the very end, where the program finds them (app_open in
   app.h) and lends them to the display server: the icon for its title bar and the dock, the
   name so that starting it again brings this window forward instead of a second copy. */
#define ICON_IMAGE_PAGE 12
#define ICON_MAGIC 0x43494e4cu          /* "LNIC" */
#define ICON_NAME_AT (4 * 4096UL - 16)  /* the name: 15 bytes and a 0 */
#define ICON_MAX (ICON_NAME_AT - 8)

/* A program whose first run is 48 to 60 KiB full leaves no room for that. It gets its name
   alone, in the last page: another marker, and the name at the very end. The display shows
   the dock's own icon for a program pinned there. */
#define NAME_IMAGE_PAGE 15
#define NAME_MAGIC 0x4d4e4e4cu          /* "LNNM" */
#define NAME_NAME_AT (4096 - 16)

/* The display server takes a window's name (which `run`, Apps and the dock's pinned programs
   look for) only from pages of the program's code run, the one run nothing can write, that
   start with a marker. The program chooses which pages it lends, so no page of the image may
   start with a marker but the one image_add_icon writes: an image with one of its own could
   name itself after any program, and is not run. Nor may an icon file bring one: its pixels
   fill the pages after the first, so one that would start a page with a marker is left out. */
static inline int marker(unsigned x) { return x == ICON_MAGIC || x == NAME_MAGIC; }
static inline const char *image_marked(const unsigned char *image) {
    for (u64 p = 0; p < IMAGE_MAX / 4096; p++)
        if (marker(*(const unsigned *)(image + p * 4096)))
            return "has an icon marker of its own (only the loader writes one)";
    return 0;
}

/* Add an icon file's bytes (tools/mkicon.py, or none: size 0) and the program's name to an
   image, whose first run it uses `first` bytes of; the image grows to that whole run. A program that reaches into those pages gets
   its name alone; one that reaches into the last, nothing. */
static inline void image_add_icon(unsigned char *image, u64 *len, u64 first, const unsigned char *icon,
                                  u64 size, const char *name) {
    if (first > NAME_IMAGE_PAGE * 4096UL) return;
    if (first > ICON_IMAGE_PAGE * 4096UL) {
        unsigned char *last = image + NAME_IMAGE_PAGE * 4096UL;
        *(unsigned *)last = NAME_MAGIC;
        for (u64 i = 0; i < 15 && name[i]; i++) last[NAME_NAME_AT + i] = (unsigned char)name[i];
        if (*len < FIRST_MAX) *len = FIRST_MAX;
        return;
    }
    if ((size && size < 8) || size > ICON_MAX) return;
    unsigned char *at = image + ICON_IMAGE_PAGE * 4096UL;
    unsigned *head = (unsigned *)at;
    for (u64 p = 4096; p < 4 * 4096; p += 4096)         /* what the icon would put at a page's start */
        if (p - 8 + 4 <= size) {
            const unsigned char *b = icon + p - 8;
            if (marker(b[0] | (unsigned)b[1] << 8 | (unsigned)b[2] << 16 | (unsigned)b[3] << 24)) size = 0;
        }
    head[0] = ICON_MAGIC;
    head[1] = (unsigned)size;
    for (u64 i = 0; i < size; i++) at[8 + i] = icon[i];
    for (u64 i = 0; i < 16; i++) at[ICON_NAME_AT + i] = 0;
    for (u64 i = 0; i < 15 && name[i]; i++) at[ICON_NAME_AT + i] = (unsigned char)name[i];
    if (*len < FIRST_MAX) *len = FIRST_MAX;
}

/* Why a file is not a program we can run, or 0. */
static inline const char *elf_image(const unsigned char *file, u64 size, unsigned char *image, u64 *len, u64 *first) {
    const struct elf64_ehdr *h = (const struct elf64_ehdr *)file;
    if (size < sizeof *h || file[0] != 0x7f || file[1] != 'E' || file[2] != 'L' || file[3] != 'F')
        return "not an ELF file";
    if (file[4] != 2 || file[5] != 1) return "not a 64-bit little-endian ELF file";
    if (h->machine != EM_AARCH64 || h->type != ET_EXEC) return "not an AArch64 program";
    if (h->entry != IMAGE_BASE) return "does not start at 0x80000000";
    if (h->phentsize != sizeof(struct elf64_phdr) || h->phoff > size ||
        (u64)h->phnum * sizeof(struct elf64_phdr) > size - h->phoff)
        return "bad program headers";
    u64 end = 0;
    *first = 0;
    for (u64 i = 0; i < IMAGE_MAX; i++) image[i] = 0;
    for (unsigned i = 0; i < h->phnum; i++) {
        const struct elf64_phdr *p = (const struct elf64_phdr *)(file + h->phoff) + i;
        if (p->type != PT_LOAD || p->memsz == 0) continue;
        if (p->flags & PF_W) return "has a writable segment (keep state in the data pages)";
        long at = image_at(p->vaddr, p->memsz);
        if (at < 0) return "does not fit in its code runs, 64 and 1984 KiB";
        if (p->filesz > p->memsz || p->offset > size || p->filesz > size - p->offset)
            return "a segment runs past the end of the file";
        for (u64 k = 0; k < p->filesz; k++) image[(u64)at + k] = file[p->offset + k];
        if ((u64)at + p->memsz > end) end = (u64)at + p->memsz;
        if ((u64)at < FIRST_MAX && (u64)at + p->memsz > *first) *first = (u64)at + p->memsz;
    }
    if (end == 0) return "has nothing to load";
    *len = end;
    return image_marked(image);
}
