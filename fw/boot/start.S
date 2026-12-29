/* SPDX-License-Identifier: MIT */
/* Pano5250 — Bare-metal RV32IM startup code */

    .section .text.start
    .global _start
    .extern main
    .extern _stack_top

_start:
    la      sp, _stack_top
    /* Zero BSS */
    la      t0, _bss_start
    la      t1, _bss_end
1:
    bgeu    t0, t1, 2f
    sw      zero, 0(t0)
    addi    t0, t0, 4
    j       1b
2:
    call    main
3:
    ebreak
    j       3b
