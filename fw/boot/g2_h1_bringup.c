/* SPDX-License-Identifier: MIT */
/* Pano5250 — G2 Rev B Phase H1 live DVI0 + UART bring-up firmware */

#include <stdint.h>
#include "pano5250_hw.h"

#define CELL(attr, ch) ((uint32_t)(((uint32_t)(attr) << 8) | (uint8_t)(ch)))

#define A_GREEN   0x00u
#define A_WHITE   0x01u
#define A_RED     0x02u
#define A_TURQ    0x03u
#define A_YELLOW  0x04u
#define A_PINK    0x05u
#define A_BLUE    0x06u
#define A_RI      0x08u
#define A_UL      0x10u
#define A_CS      0x40u
#define A_ND      0x80u

static void uart_putc(char c)
{
    while (UART_STATUS & UART_ST_TX_BUSY) {
    }
    UART_TXDATA = (uint32_t)(uint8_t)c;
}

static void uart_puts(const char *s)
{
    while (*s != '\0') uart_putc(*s++);
}

static void put_str(volatile uint32_t *ram, int row, int col, uint8_t attr, const char *s)
{
    int idx = row * 80 + col;
    while (*s != '\0' && col < 80) {
        ram[idx++] = CELL(attr, *s++);
        col++;
    }
}

static void put_hex8(volatile uint32_t *ram, int row, int col, uint8_t attr, uint32_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    int i;
    for (i = 0; i < 8; i++) {
        ram[row * 80 + col + i] = CELL(attr, hex[(v >> ((7 - i) * 4)) & 0xFu]);
    }
}

static void draw_box(volatile uint32_t *ram, int r0, int c0, int r1, int c1, uint8_t attr)
{
    int r, c;
    ram[r0 * 80 + c0] = CELL(attr, 0x8Du);
    ram[r0 * 80 + c1] = CELL(attr, 0x8Eu);
    ram[r1 * 80 + c0] = CELL(attr, 0x8Fu);
    ram[r1 * 80 + c1] = CELL(attr, 0x90u);
    for (c = c0 + 1; c < c1; c++) {
        ram[r0 * 80 + c] = CELL(attr, 0x8Bu);
        ram[r1 * 80 + c] = CELL(attr, 0x8Bu);
    }
    for (r = r0 + 1; r < r1; r++) {
        ram[r * 80 + c0] = CELL(attr, 0x8Cu);
        ram[r * 80 + c1] = CELL(attr, 0x8Cu);
    }
}

int main(void)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int i;
    uint32_t beat = 0u;
    uint32_t last_cyc = 0u;

    /* 50 MHz / 115200 baud = 434 */
    UART_DIV = 434u;
    uart_puts("\r\nPANO5250 G2 REV B H1 ONLINE\r\n");

    /* Clear 25x80 screen */
    for (i = 0; i < 2000; i++) ram[i] = CELL(A_GREEN, ' ');

    /* Configure Head 0: 1280x1024@60Hz, 25x80, 7-color, OIA rule, underline cursor */
    DISP_CTRL(DISP0_BASE)   = DISP_CTRL_OIA_RULE | DISP_CTRL_CURSOR_EN;
    DISP_CURSOR(DISP0_BASE) = (18u << 8) | 12u;

    draw_box(ram, 1, 2, 22, 77, A_BLUE);
    put_str(ram, 1, 18, A_WHITE | A_RI, " PANO5250 - IBM 5250 / 3179 / 3488 TERMINAL ");

    put_str(ram, 3, 6, A_TURQ,  "Pano Logic G2 Rev B (XC6SLX150-2FGG484) Live Hardware Bring-Up");
    put_str(ram, 4, 6, A_GREEN, "RTL Core: Clean-Room RV32IM @ 50 MHz | Video: 1280x1024@60Hz (25x80)");

    /* Color & Attribute Test Bars */
    put_str(ram, 6, 6, A_WHITE, "IBM 3179 / 3488 Color Bar Check:");
    put_str(ram, 8, 8,  A_GREEN,  "GREEN");
    put_str(ram, 8, 16, A_WHITE,  "WHITE");
    put_str(ram, 8, 24, A_RED,    "RED");
    put_str(ram, 8, 30, A_TURQ,   "TURQUOISE");
    put_str(ram, 8, 42, A_YELLOW, "YELLOW");
    put_str(ram, 8, 51, A_PINK,   "PINK");
    put_str(ram, 8, 58, A_BLUE,   "BLUE");

    put_str(ram, 10, 8,  A_GREEN  | A_RI, " REV-GRN ");
    put_str(ram, 10, 19, A_RED    | A_RI, " REV-RED ");
    put_str(ram, 10, 30, A_TURQ   | A_RI, " REV-TRQ ");
    put_str(ram, 10, 41, A_YELLOW | A_RI, " REV-YEL ");
    put_str(ram, 10, 52, A_BLUE   | A_RI, " REV-BLU ");

    put_str(ram, 12, 6,  A_WHITE, "Input Field   :");
    put_str(ram, 12, 22, A_GREEN | A_UL, "          ");
    put_str(ram, 14, 6,  A_WHITE, "Col Separator :");
    put_str(ram, 14, 22, A_TURQ  | A_CS, "0123456789");
    put_str(ram, 16, 6,  A_WHITE, "Non-Display   :");
    put_str(ram, 16, 22, A_ND    | A_UL, "SECRET");
    put_str(ram, 16, 30, A_GREEN, "(hidden by hardware ND bit)");

    put_str(ram, 18, 6,  A_YELLOW, "Phase H1 PASS: DVI0 CH7301C 12-bit DDR active.");
    put_str(ram, 20, 6,  A_GREEN,  "Next: Phase H2 Ethernet + Solstice System/38 TN5250.");

    /* OIA row 24 */
    ram[24 * 80 + 1] = CELL(A_WHITE, 0xA0u);
    put_str(ram, 24, 3,  A_WHITE, "H1 LIVE  5250/3179/3488  BEAT:");

    /* Live heartbeat loop (toggles RGB LEDs and updates OIA counter) */
    for (;;) {
        uint32_t now = TIMER_CYCLES_LO;
        if ((now - last_cyc) >= 25000000u) { /* ~0.5 s at 50 MHz */
            last_cyc = now;
            beat++;
            put_hex8(ram, 24, 34, A_YELLOW, beat);
            TIMER_GPIO_OUT = (beat & 1u) ? 0x02u : 0x04u; /* green / blue */
            if ((beat & 3u) == 0u) uart_puts(".");
        }
    }
}
