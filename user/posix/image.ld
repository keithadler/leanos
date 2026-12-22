/* The file on the card: a program's two pieces, each at its code run (tools/mkposix.sh). */
ENTRY(_start)
PHDRS { first PT_LOAD FLAGS(5); more PT_LOAD FLAGS(5); }
SECTIONS
{
    . = 0x80000000;
    .first : { *(.first) } :first
    . = 0x80400000;
    .more : { *(.more) } :more
    /DISCARD/ : { *(.comment) *(.note*) }
}
