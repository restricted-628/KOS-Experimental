ENTRY(_start)
PHDRS {
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    .text 0x10000000 : { *(.text*) *(.rodata*) } :text
    .data 0x10100000 : { *(.data*) } :data
    .bss : { *(.bss*) } :data
}
