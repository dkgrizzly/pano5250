/* SPDX-License-Identifier: MIT */
/* Pano5250 — 56 KB SRAM + 4 KB Read-Only ROM linker script for G1 (36/36 BRAMs) */

ENTRY(_start)

MEMORY
{
    SRAM (rwx) : ORIGIN = 0x00000000, LENGTH = 56K
    ROM  (rx)  : ORIGIN = 0x00010000, LENGTH = 4K
}

SECTIONS
{
    .text : {
        KEEP(*(.text.start))
        *(.text*)
    } > SRAM

    .rodata : {
        *(.rodata*)
        *(.srodata*)
    } > ROM

    .data : {
        *(.data*)
        *(.sdata*)
    } > SRAM

    .bss : {
        . = ALIGN(4);
        _bss_start = .;
        *(.bss*)
        *(.sbss*)
        *(COMMON)
        . = ALIGN(4);
        _bss_end = .;
    } > SRAM

    ASSERT(_bss_start <= 0x0000C000, "Initialized text+data must fit in 48 KB boot-initialized SRAM")
    ASSERT(_bss_end <= 0x0000D700, "Leave >= 2.25 KB stack in 56 KB SRAM")
    _stack_top = ORIGIN(SRAM) + LENGTH(SRAM);
}
