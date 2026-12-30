/* SPDX-License-Identifier: MIT */
/* Pano5250 — G2 Rev B Dual-Head (DVI0 + DVI1) live Solstice System/38 TN5250 */

#include <stddef.h>
#include <stdint.h>
#include "pano5250_hw.h"
#include "pano5250_mem.h"
#include "pano5250_net.h"
#include "pano5250_ebcdic.h"
#include "pano5250_ds5250.h"
#include "pano5250_tn5250.h"

#define CELL(attr, ch) ((uint32_t)(((uint32_t)(attr) << 8) | (uint8_t)(ch)))

#define A_GREEN   0x00u
#define A_WHITE   0x01u
#define A_RED     0x02u
#define A_TURQ    0x03u
#define A_YELLOW  0x04u
#define A_PINK    0x05u
#define A_BLUE    0x06u
#define A_RI      0x08u

static const uint8_t  MY_MAC[6]     = {0x02u, 0x52u, 0x50u, 0x00u, 0x50u, 0xF5u};
static const uint8_t  MY_IP[4]      = {10u, 25u, 50u, 245u};
static const uint8_t  HOST_IP[4]    = {10u, 25u, 48u, 233u};
static const uint16_t HEAD_PORT[2]  = {2333u, 2334u};
static const uint16_t LOCAL_PORT[2] = {40525u, 41525u};
static const uint32_t DISP_BASE[2]  = {DISP0_BASE, DISP1_BASE};
static const char    *HEAD_DEV[2]   = {"CON00", "WSC3000"};
static const char    *HEAD_TAG[2]   = {"H0 2333", "H1 2334"};

static net_stack_t     g_net;
static ds5250_t        g_ds[2];
static tn5250_client_t g_tn[2];
static uint16_t        g_cells[25 * 80];
static uint8_t         g_rx_frame[1536];
static uint8_t         g_tcp_rx[1024];
static int             g_sock[2]          = {-1, -1};
static uint32_t        g_last_gds[2]      = {0u, 0u};
static uint32_t        g_frames_rx        = 0u;
static uint32_t        g_frames_tx        = 0u;
static uint32_t        g_crc_errs         = 0u;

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

static void put_hex4(volatile uint32_t *ram, int row, int col, uint8_t attr, uint16_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    int i;
    for (i = 0; i < 4; i++) {
        ram[row * 80 + col + i] = CELL(attr, hex[(v >> ((3 - i) * 4)) & 0xFu]);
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

static uint16_t mdio_read(uint8_t phy, uint8_t reg)
{
    uint32_t cmd = (1u << 31) | ((uint32_t)(phy & 0x1Fu) << 21) | ((uint32_t)(reg & 0x1Fu) << 16);
    while (ETH_MDIO_STAT & (1u << 31)) {
    }
    ETH_MDIO_CMD = cmd;
    while (ETH_MDIO_STAT & (1u << 31)) {
    }
    return (uint16_t)(ETH_MDIO_STAT & 0xFFFFu);
}

static int eth_tx_cb(void *ctx, const uint8_t *frame, uint16_t len)
{
    uint16_t i;
    (void)ctx;
    if (len == 0u || len > 1514u) return -1;
    while (ETH_STATUS & 1u) {
    }
    for (i = 0u; i < len; i++) {
        ETH_TX_DATA = frame[i];
    }
    ETH_TX_CTRL = 1u;
    g_frames_tx++;
    return 0;
}

static int tn_tx_cb(void *ctx, const uint8_t *data, uint16_t len)
{
    int sock = *(int *)ctx;
    if (sock < 0) return -1;
    return (net_tcp_send(&g_net, sock, data, len) >= 0) ? 0 : -1;
}

static void poll_eth_rx(void)
{
    uint32_t st = ETH_STATUS;
    if (st & 4u) g_crc_errs++;
    if (st & 2u) {
        uint16_t rlen = (uint16_t)(ETH_RX_LEN & 0x7FFu);
        uint16_t i;
        if (rlen > sizeof(g_rx_frame)) rlen = sizeof(g_rx_frame);
        for (i = 0u; i < rlen; i++) {
            g_rx_frame[i] = (uint8_t)(ETH_RX_DATA & 0xFFu);
        }
        ETH_RX_LEN = 0u; /* release RX BRAM */
        g_frames_rx++;
        net_rx_frame(&g_net, g_rx_frame, rlen);
    }
}

static void render_oia_head(int h, const char *spd_str, uint32_t beat)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP_BASE[h]);
    int c;
    for (c = 0; c < 80; c++) ram[24 * 80 + c] = CELL(A_WHITE, ' ');
    ram[24 * 80 + 1] = CELL(A_WHITE, 0xA0u);
    put_str(ram, 24, 3,  A_TURQ,  HEAD_TAG[h]);
    put_str(ram, 24, 11, A_GREEN, spd_str);

    if (h == 0) {
        put_str(ram, 24, 17, A_WHITE,  "10.25.50.245");
        put_str(ram, 24, 31, A_YELLOW, "RX:");
        put_hex8(ram, 24, 34, A_YELLOW, g_frames_rx);
        put_str(ram, 24, 44, A_YELLOW, "TX:");
        put_hex8(ram, 24, 47, A_YELLOW, g_frames_tx);
        put_str(ram, 24, 57, A_TURQ,   "GDS:");
        put_hex4(ram, 24, 61, A_TURQ, (uint16_t)g_tn[0].records_rx);
        put_str(ram, 24, 67, A_WHITE,  "B:");
        put_hex8(ram, 24, 69, A_WHITE, beat);
    } else {
        /* Head 1 OIA: station 30-00 info + 7-color CH7301C verification swatch */
        static const uint8_t sw_attr[7] = {
            A_GREEN, A_WHITE, A_RED, A_TURQ, A_YELLOW, A_PINK, A_BLUE
        };
        static const char sw_ch[7] = {'G', 'W', 'R', 'T', 'Y', 'P', 'B'};
        int k;
        put_str(ram, 24, 17, A_WHITE, "30-00");
        put_str(ram, 24, 24, A_TURQ,  "GDS:");
        put_hex4(ram, 24, 28, A_TURQ, (uint16_t)g_tn[1].records_rx);
        put_str(ram, 24, 34, A_YELLOW, "CRC:");
        put_hex4(ram, 24, 38, A_YELLOW, (uint16_t)g_crc_errs);
        for (k = 0; k < 7; k++) {
            ram[24 * 80 + 52 + k * 2] = CELL(sw_attr[k] | A_RI, sw_ch[k]);
            ram[24 * 80 + 53 + k * 2] = CELL(A_WHITE, ' ');
        }
        put_str(ram, 24, 67, A_WHITE, "B:");
        put_hex8(ram, 24, 69, A_WHITE, beat);
    }
}

static void flush_5250_screen(int h)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP_BASE[h]);
    int i;
    ds5250_render_to_cells(&g_ds[h], g_cells, 0u, 24u);
    for (i = 0; i < 24 * 80; i++) {
        ram[i] = (uint32_t)g_cells[i];
    }
    DISP_CURSOR(DISP_BASE[h]) = ((uint32_t)g_ds[h].cur_col << 8) | (uint32_t)g_ds[h].cur_row;
}

static void init_head_banner(int h)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP_BASE[h]);
    int i;
    DISP_CTRL(DISP_BASE[h])   = DISP_CTRL_OIA_RULE | DISP_CTRL_CURSOR_EN;
    DISP_CURSOR(DISP_BASE[h]) = 0u;
    for (i = 0; i < 25 * 80; i++) ram[i] = CELL(A_GREEN, ' ');

    if (h == 0) {
        put_str(ram, 2, 6, A_WHITE | A_RI, " PANO5250 G2 REV B - DVI0 HEAD 0 (CONSOLE 0.0) ");
        put_str(ram, 4, 6, A_TURQ,  "Local IP  : 10.25.50.245   MAC: 02:52:50:00:50:F5");
        put_str(ram, 5, 6, A_TURQ,  "Host S/38 : 10.25.48.233:2333 (IBM-3179-2)");
    } else {
        put_str(ram, 2, 6, A_WHITE | A_RI, " PANO5250 G2 REV B - DVI1 HEAD 1 (STATION 30-00) ");
        put_str(ram, 4, 6, A_TURQ,  "Local IP  : 10.25.50.245   MAC: 02:52:50:00:50:F5");
        put_str(ram, 5, 6, A_TURQ,  "Host S/38 : 10.25.48.233:2334 (IBM-3179-2)");
    }
    put_str(ram, 7, 6, A_GREEN, "PHY Scan  : searching MDIO 0..31...");
}

int main(void)
{
    int i, h;
    uint8_t phy_addr = 0xFFu;
    uint16_t phy_id1 = 0u, bmsr = 0u, pssr = 0u;
    uint32_t last_cyc = 0u, beat = 0u;
    uint8_t link_up = 0u;
    const char *spd_str = "NO-LK";

    UART_DIV = 434u;
    uart_puts("\r\nPANO5250 G2 REV B DUAL-HEAD H2B BOOT\r\n");

    init_head_banner(0);
    init_head_banner(1);

    /* Default to GMII 1000M RX/TX enabled */
    ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN;

    /* Scan MDIO for Marvell 88E1119R (ID1 = 0x0141) or first responding PHY */
    for (i = 0; i < 32; i++) {
        uint16_t id1 = mdio_read((uint8_t)i, 2u);
        if (id1 == 0x0141u) {
            phy_addr = (uint8_t)i;
            phy_id1 = id1;
            break;
        }
        if (phy_addr == 0xFFu && id1 != 0xFFFFu && id1 != 0x0000u) {
            phy_addr = (uint8_t)i;
            phy_id1 = id1;
        }
    }
    if (phy_addr == 0xFFu) phy_addr = 0u;

    for (h = 0; h < 2; h++) {
        volatile uint32_t *ram = DISP_CELL_RAM(DISP_BASE[h]);
        put_str(ram, 7, 18, A_GREEN,  "                              ");
        put_str(ram, 7, 18, A_YELLOW, "PHY=");
        put_hex4(ram, 7, 22, A_YELLOW, phy_addr);
        put_str(ram, 7, 28, A_YELLOW, "ID1=");
        put_hex4(ram, 7, 32, A_YELLOW, phy_id1);
    }

    net_init(&g_net, MY_MAC, MY_IP, eth_tx_cb, NULL);
    for (h = 0; h < 2; h++) {
        ds5250_init(&g_ds[h], DS_MODEL_3179_2, CP_037);
        tn5250_init(&g_tn[h], &g_ds[h], NULL, HEAD_DEV[h], "IBM-3179-2", 37u,
                    tn_tx_cb, &g_sock[h]);
    }

    for (;;) {
        uint32_t now = TIMER_CYCLES_LO;
        poll_eth_rx();

        for (h = 0; h < 2; h++) {
            if (g_sock[h] >= 0 && g_net.sockets[g_sock[h]].state == TCP_ESTABLISHED) {
                int n = net_tcp_recv(&g_net, g_sock[h], g_tcp_rx, sizeof(g_tcp_rx));
                if (n > 0) {
                    tn5250_rx(&g_tn[h], g_tcp_rx, (uint16_t)n);
                    if (g_tn[h].records_rx != g_last_gds[h]) {
                        g_last_gds[h] = g_tn[h].records_rx;
                        flush_5250_screen(h);
                        uart_puts(h == 0 ? "[H0 GDS]\r\n" : "[H1 GDS]\r\n");
                    }
                }
            }
        }

        if ((now - last_cyc) >= 25000000u) { /* ~0.5 s at 50 MHz */
            last_cyc = now;
            beat++;
            TIMER_GPIO_OUT = (beat & 1u) ? 0x02u : 0x04u;

            if (!link_up) {
                bmsr = mdio_read(phy_addr, 1u);
                bmsr = mdio_read(phy_addr, 1u);
                if (bmsr & (1u << 2)) {
                    uint8_t spd_bits;
                    pssr = mdio_read(phy_addr, 17u);
                    spd_bits = (uint8_t)((pssr >> 14) & 3u);
                    if (spd_bits == 2u) {
                        ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN;
                        spd_str = "1000M";
                    } else if (spd_bits == 1u) {
                        ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_MII_MODE;
                        spd_str = " 100M";
                    } else {
                        ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_MII_MODE;
                        spd_str = "  10M";
                    }
                    link_up = 1u;
                }
            } else if (!g_net.peer_valid) {
                (void)net_tx_arp_request(&g_net, HOST_IP);
            } else {
                for (h = 0; h < 2; h++) {
                    if (g_sock[h] < 0 || g_net.sockets[g_sock[h]].state == TCP_CLOSED) {
                        g_sock[h] = net_tcp_connect(&g_net, HOST_IP, g_net.peer_mac,
                                                    (uint16_t)(LOCAL_PORT[h] + (beat & 0xFFu)),
                                                    HEAD_PORT[h]);
                    }
                }
            }

            render_oia_head(0, spd_str, beat);
            render_oia_head(1, spd_str, beat);
        }
    }
}
