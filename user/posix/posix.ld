/* A C program with writable globals (user/posix/leanos.c), before it is made one flat piece
   for user.ld: code, constants and .data's first values in the code run, .data and .bss in
   the data pages. */
ENTRY(_start)
SECTIONS
{
    . = 0x80000000;
    .text : {
        KEEP(*(.text.start)) *(.text .text.*) *(.rodata .rodata.*)
        . = ALIGN(8);
        __init_array_start = .; KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) .init_array)) __init_array_end = .;
        __fini_array_start = .; KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*) .fini_array)) __fini_array_end = .;
        . = ALIGN(16);
        __data_load = .;
    }
    .data 0x80010000 : AT(__data_load) { __data_start = .; *(.data .data.*) *(.got .got.*) . = ALIGN(16); __data_end = .; }
    .bss : { *(.bss .bss.*) *(COMMON) }
    ASSERT(SIZEOF(.text) + SIZEOF(.data) <= 61440, "larger than 60 KiB: the code run less the page its name is in")
    ASSERT(. <= 0x80018000, "more than 32 KiB of globals")
    ASSERT(SIZEOF(.tdata) + SIZEOF(.tbss) == 0, "no thread-local variables: there is no program header to find them by")
    .tdata : { *(.tdata .tdata.*) }
    .tbss : { *(.tbss .tbss.*) }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
