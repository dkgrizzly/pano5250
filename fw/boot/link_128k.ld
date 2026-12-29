/* SPDX-License-Identifier: MIT */
/* Pano5250 — 128 KB BRAM linker script for G2 Rev B Phase H2 live firmware */

OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY
{
    SRAM (rwx) : ORIGIN = 0x00000000, LENGTH = 128K
}

SECTIONS
{
    .text : {
        *(.text.start)
        *(.text.boot)
        *(.text*)
    } > SRAM

    .rodata : {
        *(.rodata*)
        *(.srodata*)
    } > SRAM

    .data : {
        *(.data*)
        *(.sdata*)
    } > SRAM

    .bss (NOLOAD) : {
        . = ALIGN(4);
        _bss_start = .;
        *(.bss*)
        *(.sbss*)
        *(COMMON)
        . = ALIGN(4);
        _bss_end = .;
    } > SRAM

    _stack_top = ORIGIN(SRAM) + LENGTH(SRAM);
}
