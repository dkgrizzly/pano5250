/* SPDX-License-Identifier: MIT */
/* Pano5250 — Bare-metal RV32IM startup code */

    .section .text.start
    .global _start
    .extern main
    .extern _stack_top
#ifdef G1_LPDDR_BOOT
    .extern lpddr_boot_init
#endif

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
#ifdef G1_LPDDR_BOOT
    call    lpddr_boot_init
    li      sp, 0x41FFFFF0
#endif
    call    main
3:
    ebreak
    j       3b
