/* Link-only fixture, not a complete application linker script. */
OUTPUT_ARCH(sh)
ENTRY(_overlay_entry)
PHDRS {
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = SLOT_BASE;
    .text : { *(.text .text.*) *(.rodata .rodata.*) } :code
    . = ALIGN(4096);
    .data : { *(.data .data.*) } :data
    /* SH GCC emits legacy .ctors/.dtors. Normalize priorities into
       forward initialization and reverse finalization order. */
    .ovl_init ALIGN(4) : {
        KEEP(*(SORT_BY_INIT_PRIORITY(.ctors.*))) KEEP(*(.ctors))
    } :data
    .ovl_fini ALIGN(4) : {
        KEEP(*(SORT_BY_INIT_PRIORITY(.dtors.*))) KEEP(*(.dtors))
    } :data
    .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) } :data
    /DISCARD/ : { *(.comment) *(.note.GNU-stack) }
}
