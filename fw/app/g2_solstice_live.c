/* SPDX-License-Identifier: MIT */
/* Pano5250 — G2 Rev B Phase H2 live Ethernet -> Solstice System/38 TN5250 */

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

static const uint8_t MY_MAC[6]    = {0x02u, 0x52u, 0x50u, 0x00u, 0x50u, 0xF5u};
static const uint8_t MY_IP[4]     = {10u, 25u, 50u, 245u};
static const uint8_t HOST_IP[4]   = {10u, 25u, 48u, 233u};
static const uint16_t HOST_PORT   = 2333u;
static const uint16_t LOCAL_PORT  = 40525u;

static net_stack_t     g_net;
static ds5250_t        g_ds;
static tn5250_client_t g_tn;
static uint16_t        g_cells[25 * 80];
static uint8_t         g_rx_frame[1536];
static uint8_t         g_tcp_rx[1024];
static int             g_sock = -1;
static uint32_t        g_frames_rx = 0u;
static uint32_t        g_frames_tx = 0u;
static uint32_t        g_crc_errs  = 0u;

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

static void render_oia(volatile uint32_t *ram, const char *state_str,
                       const char *spd_str, uint32_t beat)
{
    int c;
    for (c = 0; c < 80; c++) ram[24 * 80 + c] = CELL(A_WHITE, ' ');
    ram[24 * 80 + 1] = CELL(A_WHITE, 0xA0u);
    put_str(ram, 24, 3,  A_TURQ,   state_str);
    put_str(ram, 24, 11, A_GREEN,  spd_str);
    put_str(ram, 24, 17, A_WHITE,  "10.25.50.245");
    put_str(ram, 24, 31, A_YELLOW, "RX:");
    put_hex8(ram, 24, 34, A_YELLOW, g_frames_rx);
    put_str(ram, 24, 44, A_YELLOW, "TX:");
    put_hex8(ram, 24, 47, A_YELLOW, g_frames_tx);
    put_str(ram, 24, 57, A_TURQ,   "GDS:");
    put_hex4(ram, 24, 61, A_TURQ, (uint16_t)g_tn.records_rx);
    put_str(ram, 24, 67, A_WHITE,  "B:");
    put_hex8(ram, 24, 69, A_WHITE, beat);
}

static void flush_5250_screen(volatile uint32_t *ram)
{
    int i;
    ds5250_render_to_cells(&g_ds, g_cells, 0u, 24u);
    for (i = 0; i < 24 * 80; i++) {
        ram[i] = (uint32_t)g_cells[i];
    }
    DISP_CURSOR(DISP0_BASE) = ((uint32_t)g_ds.cur_col << 8) | (uint32_t)g_ds.cur_row;
}

int main(void)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int i;
    uint8_t phy_addr = 0xFFu;
    uint16_t phy_id1 = 0u, bmsr = 0u, pssr = 0u;
    uint32_t last_cyc = 0u, beat = 0u;
    uint32_t last_gds_rx = 0u;
    uint8_t link_up = 0u, screen_active = 0u;
    const char *spd_str = "NO-LK";
    const char *st_str  = "MDIO  ";

    UART_DIV = 434u;
    uart_puts("\r\nPANO5250 G2 REV B H2 LIVE BOOT\r\n");

    DISP_CTRL(DISP0_BASE)   = DISP_CTRL_OIA_RULE | DISP_CTRL_CURSOR_EN;
    DISP_CURSOR(DISP0_BASE) = 0u;
    for (i = 0; i < 25 * 80; i++) ram[i] = CELL(A_GREEN, ' ');

    put_str(ram, 2, 6, A_WHITE | A_RI, " PANO5250 G2 REV B - PHASE H2 LIVE SOLSTICE S/38 ");
    put_str(ram, 4, 6, A_TURQ,  "Local IP  : 10.25.50.245   MAC: 02:52:50:00:50:F5");
    put_str(ram, 5, 6, A_TURQ,  "Host S/38 : 10.25.48.233:2333 (IBM-3179-2)");
    put_str(ram, 7, 6, A_GREEN, "PHY Scan  : searching MDIO 0..31...");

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

    put_str(ram, 7, 18, A_YELLOW, "PHY=");
    put_hex4(ram, 7, 22, A_YELLOW, phy_addr);
    put_str(ram, 7, 28, A_YELLOW, "ID1=");
    put_hex4(ram, 7, 32, A_YELLOW, phy_id1);
    put_str(ram, 7, 37, A_GREEN, "                ");

    net_init(&g_net, MY_MAC, MY_IP, eth_tx_cb, NULL);
    ds5250_init(&g_ds, DS_MODEL_3179_2, CP_037);
    tn5250_init(&g_tn, &g_ds, NULL, "CON00", "IBM-3179-2", 37u, tn_tx_cb, &g_sock);

    for (;;) {
        uint32_t now = TIMER_CYCLES_LO;
        poll_eth_rx();

        if (g_sock >= 0 && g_net.sockets[g_sock].state == TCP_ESTABLISHED) {
            int n = net_tcp_recv(&g_net, g_sock, g_tcp_rx, sizeof(g_tcp_rx));
            if (n > 0) {
                tn5250_rx(&g_tn, g_tcp_rx, (uint16_t)n);
                if (g_tn.records_rx != last_gds_rx) {
                    last_gds_rx = g_tn.records_rx;
                    screen_active = 1u;
                    flush_5250_screen(ram);
                    uart_puts("[TN5250 GDS]\r\n");
                }
            }
        }

        if ((now - last_cyc) >= 25000000u) { /* ~0.5 s at 50 MHz */
            last_cyc = now;
            beat++;
            TIMER_GPIO_OUT = (beat & 1u) ? 0x02u : 0x04u;

            if (!link_up) {
                bmsr = mdio_read(phy_addr, 1u);
                bmsr = mdio_read(phy_addr, 1u); /* latch-low clear */
                if (!screen_active) {
                    put_str(ram, 9, 6, A_WHITE, "PHY BMSR  : ");
                    put_hex4(ram, 9, 18, A_YELLOW, bmsr);
                }
                if (bmsr & (1u << 2)) {
                    uint8_t spd_bits;
                    pssr = mdio_read(phy_addr, 17u);
                    spd_bits = (uint8_t)((pssr >> 14) & 3u);
                    if (spd_bits == 2u) {
                        ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN; /* GMII 1000M */
                        spd_str = "1000M";
                    } else if (spd_bits == 1u) {
                        ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_MII_MODE;
                        spd_str = " 100M";
                    } else {
                        ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_MII_MODE;
                        spd_str = "  10M";
                    }
                    link_up = 1u;
                    st_str = "ARP   ";
                    if (!screen_active) {
                        put_str(ram, 10, 6, A_GREEN, "Link UP   : PSSR=");
                        put_hex4(ram, 10, 23, A_YELLOW, pssr);
                        put_str(ram, 10, 29, A_GREEN, spd_str);
                    }
                }
            } else if (!g_net.peer_valid) {
                st_str = "ARP   ";
                (void)net_tx_arp_request(&g_net, HOST_IP);
                if (!screen_active) {
                    put_str(ram, 12, 6, A_YELLOW, "ARP       : resolving 10.25.48.233...");
                }
            } else if (g_sock < 0 || g_net.sockets[g_sock].state == TCP_CLOSED) {
                st_str = "TCP   ";
                g_sock = net_tcp_connect(&g_net, HOST_IP, g_net.peer_mac,
                                         LOCAL_PORT + (uint16_t)(beat & 0xFFu), HOST_PORT);
                if (!screen_active) {
                    put_str(ram, 12, 6, A_GREEN,  "ARP OK    : peer MAC resolved           ");
                    put_str(ram, 14, 6, A_YELLOW, "TCP       : connecting 10.25.48.233:2333");
                }
            } else if (g_net.sockets[g_sock].state == TCP_ESTABLISHED) {
                st_str = screen_active ? "TN5250" : "ESTAB ";
                if (!screen_active) {
                    put_str(ram, 14, 6, A_GREEN,  "TCP OK    : waiting for S/38 GDS record ");
                }
            }

            if (!screen_active) {
                put_str(ram, 16, 6, A_WHITE, "CRC Errs  : ");
                put_hex8(ram, 16, 18, A_RED, g_crc_errs);
            }
            render_oia(ram, st_str, spd_str, beat);
        }
    }
}
