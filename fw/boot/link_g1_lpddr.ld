/* SPDX-License-Identifier: MIT */
/* Pano5250 — 48 KB BRAM SRAM + 8 KB ROM + 32 MB LPDDR data linker script for G1 (36/36 BRAMs) */

ENTRY(_start)

MEMORY
{
    SRAM  (rwx) : ORIGIN = 0x00000000, LENGTH = 48K
    ROM   (rx)  : ORIGIN = 0x00010000, LENGTH = 8K
    LPDDR (rw)  : ORIGIN = 0x40000000, LENGTH = 32M
}

SECTIONS
{
    .text : {
        KEEP(*(.text.start))
        *(.text*)
    } > SRAM

    .rotext : {
        *(.rotext*)
    } > ROM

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

    /* Reserve 0x40000000..0x4000003F for boot LPDDR calibration scratch patterns */
    .lpddr_bss (NOLOAD) : {
        . = 0x40;
        . = ALIGN(4);
        _lpddr_bss_start = .;
        *(.lpddr_bss*)
        . = ALIGN(4);
        _lpddr_bss_end = .;
    } > LPDDR

    ASSERT(_bss_start <= 0x0000BE00, "Initialized text+data must fit in 48 KB BRAM")
    ASSERT(_bss_end   <= 0x0000BE80, "Leave >= 384 B BRAM boot stack for lpddr_boot_init")
    _stack_top = ORIGIN(SRAM) + LENGTH(SRAM);
}
