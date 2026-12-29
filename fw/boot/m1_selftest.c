/* SPDX-License-Identifier: MIT */
/* Pano5250 — M1 bare-metal RV32IM SoC self-test firmware */

#include <stdint.h>
#include "pano5250_hw.h"

static void uart_putc(char c)
{
    while (UART_STATUS & UART_ST_TX_BUSY) {
    }
    UART_TXDATA = (uint32_t)(uint8_t)c;
}

static void uart_puts(const char *s)
{
    while (*s != '\0') {
        uart_putc(*s++);
    }
}

static uint8_t spi_xfer(uint8_t v)
{
    SPI_DATA = (uint32_t)v;
    while (SPI_STATUS & SPI_ST_BUSY) {
    }
    return (uint8_t)(SPI_DATA & 0xFFu);
}

static int rv32im_selftest(void)
{
    volatile int32_t a = -12345;
    volatile int32_t b = 67;
    volatile uint32_t ua = 0x00123456u;
    volatile uint32_t ub = 0x0000007Fu;
    volatile uint8_t buf[4];

    if ((a * b) != -827115) return 1;
    if ((a / b) != -184) return 2;
    if ((a % b) != -17) return 3;
    if ((ua / ub) != (0x00123456u / 0x7Fu)) return 4;
    if ((ua % ub) != (0x00123456u % 0x7Fu)) return 5;

    buf[0] = 0xDE;
    buf[1] = 0xAD;
    buf[2] = 0xBE;
    buf[3] = 0xEF;
    if (buf[0] != 0xDE || buf[1] != 0xAD || buf[2] != 0xBE || buf[3] != 0xEF)
        return 6;

    return 0;
}

int main(void)
{
    int err;
    uint8_t rx;

    /* Fast divider for simulation */
    UART_DIV = 4u;
    SPI_DIV  = 1u;

    err = rv32im_selftest();
    if (err != 0) {
        TIMER_GPIO_OUT = 0xE0u | (uint32_t)err;
        uart_puts("FAIL CPU\n");
        return err;
    }

    /* SPI loopback check (MOSI tied to MISO in testbench) */
    SPI_CTRL = 0u;
    rx = spi_xfer(0xA5u);
    SPI_CTRL = 1u;
    if (rx != 0xA5u) {
        TIMER_GPIO_OUT = 0xE8u;
        uart_puts("FAIL SPI\n");
        return 8;
    }

    /* Write test pattern to Display Head 0 */
    DISP_CTRL(DISP0_BASE) = DISP_CTRL_OIA_RULE | DISP_CTRL_CURSOR_EN;
    DISP_CURSOR(DISP0_BASE) = (2u << 8) | 1u;
    DISP_CELL_RAM(DISP0_BASE)[0] = 0x0041u; /* 'A' Green */
    DISP_CELL_RAM(DISP0_BASE)[1] = 0x0242u; /* 'B' Red */

    /* Read cycle timer to ensure it increments */
    if (TIMER_CYCLES_LO == 0u) {
        TIMER_GPIO_OUT = 0xE9u;
        return 9;
    }

    uart_puts("PANO5250 M1 OK\n");
    while (UART_STATUS & UART_ST_TX_BUSY) {
    }
    TIMER_GPIO_OUT = 0x55u;
    return 0;
}
