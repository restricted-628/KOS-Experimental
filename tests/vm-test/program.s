! Static user image. Visit four code pages, then return to evicted text.
.section .text
.global _start
    trapa #0x77  ! Wrong entry point must fail
_start:
    mov.l @r5,r6
    mov.l @(4,r5),r0
    add r0,r6
    add r4,r6
    mov.l next,r1
    jsr @r1
    nop
    mov r6,r4
    mov #0,r0
    trapa #0x78
.balign 4
next: .long second
.org 4096
second:
    mov.l more,r1
    jmp @r1
    add #1,r6
.balign 4
more: .long third
.org 8192
third:
    mov.l last,r1
    jmp @r1
    add #2,r6
.balign 4
last: .long fourth
.org 12288
fourth:
    rts
    add #3,r6
.data
.long 31
.bss
.space 4
