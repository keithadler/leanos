/* A C program with writable globals (user/posix/leanos.c), before tools/mkposix.sh makes it
   the two pieces user/posix/image.ld takes: the start in the first code run (whose last
   pages the loader gives its name and icon), all the rest of the code, the constants and
   .data's first values in the second, and .data and .bss in the data pages. */
ENTRY(_start)
SECTIONS
{
    . = 0x80000000;
    .first : { KEEP(*(.text.start)) }
    . = 0x80400000;
    .text : {
        *(.text .text.*) *(.rodata .rodata.*)
        . = ALIGN(8);
        __init_array_start = .; KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) .init_array)) __init_array_end = .;
        __fini_array_start = .; KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*) .fini_array)) __fini_array_end = .;
        . = ALIGN(16);
        __data_load = .;
    }
    .data 0x80010000 : AT(__data_load) { __data_start = .; *(.data .data.*) *(.got .got.*) . = ALIGN(16); __data_end = .; }
    .bss : { *(.bss .bss.*) *(COMMON) }
    ASSERT(SIZEOF(.first) <= 4096, "more than the start in the first page")
    ASSERT(SIZEOF(.text) + SIZEOF(.data) <= 112 * 4096, "larger than 448 KiB, the second code run")
    ASSERT(. <= 0x80018000, "more than 32 KiB of globals")
    ASSERT(SIZEOF(.tdata) + SIZEOF(.tbss) == 0, "no thread-local variables: there is no program header to find them by")
    .tdata : { *(.tdata .tdata.*) }
    .tbss : { *(.tbss .tbss.*) }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
