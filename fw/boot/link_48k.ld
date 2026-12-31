/* SPDX-License-Identifier: MIT */
/* Pano5250 — 48 KB split BRAM SRAM linker script for Pano Logic G1 (32K + 16K) */

ENTRY(_start)

MEMORY
{
    SRAM (rwx) : ORIGIN = 0x00000000, LENGTH = 48K
}

SECTIONS
{
    .text : {
        KEEP(*(.text.start))
        *(.text*)
        *(.rodata*)
    } > SRAM

    .data : {
        *(.data*)
        *(.sdata*)
    } > SRAM

    _data_end = .;
    ASSERT(_data_end <= 0x00008000, "Code and initialized data must fit in 32 KB lower BRAM bank")

    .bss : {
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
