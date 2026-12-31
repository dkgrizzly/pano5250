/* SPDX-License-Identifier: MIT */
/* Pano5250 — Pano Logic G1 Single-Head VGA + 10/100 MII TN5250 + UART Kbd */

#include <stddef.h>
#include <stdint.h>
#include "pano5250_hw.h"
#include "pano5250_mem.h"
#include "pano5250_net.h"
#include "pano5250_ebcdic.h"
#include "pano5250_hid.h"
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

static const uint8_t  MY_MAC[6]   = {0x02u, 0x52u, 0x50u, 0x00u, 0x50u, 0xF6u};
static const uint8_t  MY_IP[4]    = {10u, 25u, 50u, 246u};
static const uint8_t  HOST_IP[4]  = {10u, 25u, 48u, 233u};
static const uint16_t HOST_PORT   = 2333u;
static const uint16_t LOCAL_PORT  = 40525u;
static const char    *DEV_NAME    = "CON00";

static net_stack_t     g_net;
static ds5250_t        g_ds;
static tn5250_client_t g_tn;
static uint16_t        g_cells[25 * 80];
static uint8_t         g_rx_frame[1536];
static uint8_t         g_tcp_rx[1024];
static uint8_t         g_mdt_buf[256];
static int             g_sock           = -1;
static uint32_t        g_syn_age        = 0u;
static uint32_t        g_last_gds       = 0u;
static uint32_t        g_frames_rx      = 0u;
static uint32_t        g_frames_tx      = 0u;
static uint32_t        g_crc_errs       = 0u;
static uint8_t         g_prev_crc_stick = 0u;
static uint8_t         g_last_key       = 0u;
static uint8_t         g_esc_state      = 0u; /* 0=idle, 1=ESC, 2=CSI, 3=SS3 */
static uint8_t         g_csi_arg        = 0u;
static uint32_t        g_ms_now         = 0u;
static uint32_t        g_ms_last_cyc    = 0u;

static void uart_putc(char c)
{
    uint32_t lim = 200000u;
    while ((UART_STATUS & UART_ST_TX_BUSY) && (--lim != 0u)) {
    }
    UART_TXDATA = (uint32_t)(uint8_t)c;
}

static void uart_puts(const char *s)
{
    while (*s != '\0') uart_putc(*s++);
}

static void uart_hex4(uint16_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    int i;
    for (i = 0; i < 4; i++) {
        uart_putc(hex[(v >> ((3 - i) * 4)) & 0xFu]);
    }
}

static uint32_t timer_ms(void)
{
    uint32_t now = TIMER_CYCLES_LO;
    uint32_t diff = now - g_ms_last_cyc;
    if (diff >= 25000u) {
        uint32_t dm = diff / 25000u;
        g_ms_now += dm;
        g_ms_last_cyc += dm * 25000u;
    }
    return g_ms_now;
}

static void delay_ms(uint32_t ms)
{
    uint32_t t0 = timer_ms();
    while ((timer_ms() - t0) < ms) {
    }
}

static void put_str(volatile uint32_t *ram, int row, int col, uint8_t attr, const char *s)
{
    int idx = row * 80 + col;
    while (*s != '\0' && col < 80) {
        ram[idx++] = CELL(attr, *s++);
        col++;
    }
}

static void put_hex2(volatile uint32_t *ram, int row, int col, uint8_t attr, uint8_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    ram[row * 80 + col]     = CELL(attr, hex[(v >> 4) & 0xFu]);
    ram[row * 80 + col + 1] = CELL(attr, hex[v & 0xFu]);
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
    uint32_t lim = 200000u;
    while ((ETH_MDIO_STAT & (1u << 31)) && (--lim != 0u)) {
    }
    ETH_MDIO_CMD = cmd;
    lim = 200000u;
    while ((ETH_MDIO_STAT & (1u << 31)) && (--lim != 0u)) {
    }
    return (uint16_t)(ETH_MDIO_STAT & 0xFFFFu);
}

static int scan_phy(uint8_t *phy_addr_out, uint16_t *phy_id1_out)
{
    int i;
    uint8_t fallback_addr = 0xFFu;
    uint16_t fallback_id1 = 0u;
    for (i = 0; i < 32; i++) {
        uint16_t id1 = mdio_read((uint8_t)i, 2u);
        if (id1 == 0x0022u) { /* Micrel KSZ8721BL OUI */
            *phy_addr_out = (uint8_t)i;
            *phy_id1_out  = id1;
            return 1;
        }
        if (fallback_addr == 0xFFu && id1 != 0xFFFFu && id1 != 0x0000u) {
            fallback_addr = (uint8_t)i;
            fallback_id1  = id1;
        }
    }
    if (fallback_addr != 0xFFu) {
        *phy_addr_out = fallback_addr;
        *phy_id1_out  = fallback_id1;
        return 1;
    }
    *phy_addr_out = 0u;
    *phy_id1_out  = 0xFFFFu;
    return 0;
}

static int eth_tx_cb(void *ctx, const uint8_t *frame, uint16_t len)
{
    uint16_t i;
    uint32_t lim = 200000u;
    (void)ctx;
    if (len == 0u || len > 1514u) return -1;
    while ((ETH_STATUS & 1u) && (--lim != 0u)) {
    }
    if (lim == 0u) return -1;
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
    uint8_t stick = (uint8_t)((st & 4u) != 0u);
    if (stick && !g_prev_crc_stick) g_crc_errs++;
    g_prev_crc_stick = stick;
    if (st & 2u) {
        uint16_t rlen = (uint16_t)(ETH_RX_LEN & 0x7FFu);
        uint16_t i;
        if (rlen > sizeof(g_rx_frame)) rlen = sizeof(g_rx_frame);
        for (i = 0u; i < rlen; i++) {
            g_rx_frame[i] = (uint8_t)(ETH_RX_DATA & 0xFFu);
        }
        ETH_RX_LEN = 0u;
        g_frames_rx++;
        net_rx_frame(&g_net, g_rx_frame, rlen);
    }
}

static void flush_5250_screen(void)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int i;
    ds5250_render_to_cells(&g_ds, g_cells, 0u, 24u);
    for (i = 0; i < 24 * 80; i++) {
        ram[i] = (uint32_t)g_cells[i];
    }
    DISP_CURSOR(DISP0_BASE) = ((uint32_t)g_ds.cur_col << 8) | (uint32_t)g_ds.cur_row;
}

static void dispatch_key_event(pano5250_key_event_t ev)
{
    int mdt_len;
    if (ev.kind == KEY_ACT_NONE) return;
    mdt_len = ds5250_handle_key(&g_ds, ev, g_mdt_buf, sizeof(g_mdt_buf));
    if (g_tn.records_rx > 0u) {
        flush_5250_screen();
    }
    if (mdt_len > 0 && g_sock >= 0 && g_net.sockets[g_sock].state == TCP_ESTABLISHED) {
        (void)tn5250_send_gds(&g_tn, 0x03u, g_mdt_buf, (uint16_t)mdt_len);
        uart_puts("[GDS TX]\r\n");
    }
}

static void poll_uart_kbd(void)
{
    while (UART_STATUS & UART_ST_RX_VALID) {
        uint8_t b = (uint8_t)(UART_RXDATA & 0xFFu);
        pano5250_key_event_t ev;
        ev.kind = KEY_ACT_NONE;
        ev.value = 0u;
        g_last_key = b;

        if (g_esc_state == 1u) {
            if (b == '[') {
                g_esc_state = 2u;
                g_csi_arg = 0u;
            } else if (b == 'O') {
                g_esc_state = 3u;
            } else {
                g_esc_state = 0u;
                ev.kind = KEY_ACT_ATTN;
            }
        } else if (g_esc_state == 2u) {
            if (b >= '0' && b <= '9') {
                g_csi_arg = (uint8_t)(g_csi_arg * 10u + (b - '0'));
            } else {
                g_esc_state = 0u;
                if (b == 'A') ev.kind = KEY_ACT_UP;
                else if (b == 'B') ev.kind = KEY_ACT_DOWN;
                else if (b == 'C') ev.kind = KEY_ACT_RIGHT;
                else if (b == 'D') ev.kind = KEY_ACT_LEFT;
                else if (b == 'H') ev.kind = KEY_ACT_HOME;
                else if (b == 'Z') ev.kind = KEY_ACT_BACKTAB;
                else if (b == '~' && g_csi_arg == 3u) ev.kind = KEY_ACT_DELETE;
            }
        } else if (g_esc_state == 3u) {
            g_esc_state = 0u;
            if (b == 'P') { ev.kind = KEY_ACT_AID; ev.value = AID_PF1; }
            else if (b == 'Q') { ev.kind = KEY_ACT_AID; ev.value = (uint8_t)(AID_PF1 + 1u); }
            else if (b == 'R') { ev.kind = KEY_ACT_AID; ev.value = (uint8_t)(AID_PF1 + 2u); }
            else if (b == 'S') { ev.kind = KEY_ACT_AID; ev.value = (uint8_t)(AID_PF1 + 3u); }
        } else if (b == 0x1Bu) {
            g_esc_state = 1u;
        } else if (b == '\r' || b == '\n') {
            ev.kind = KEY_ACT_AID;
            ev.value = AID_ENTER;
        } else if (b == 0x08u || b == 0x7Fu) {
            ev.kind = KEY_ACT_BACKSPACE;
        } else if (b == '\t') {
            ev.kind = KEY_ACT_TAB;
        } else if (b == 0x12u) { /* Ctrl+R */
            ev.kind = KEY_ACT_RESET;
        } else if (b == 0x03u) { /* Ctrl+C */
            ev.kind = KEY_ACT_ATTN;
        } else if (b >= 0x20u && b <= 0x7Eu) {
            ev.kind = KEY_ACT_CHAR;
            ev.value = b;
            uart_putc((char)b);
        }

        if (ev.kind != KEY_ACT_NONE) {
            dispatch_key_event(ev);
        }
    }
}

static void service_net_and_tn5250(void)
{
    poll_eth_rx();
    if (g_sock >= 0 && g_net.sockets[g_sock].state == TCP_ESTABLISHED) {
        int n = net_tcp_recv(&g_net, g_sock, g_tcp_rx, sizeof(g_tcp_rx));
        if (n > 0) {
            tn5250_rx(&g_tn, g_tcp_rx, (uint16_t)n);
            if (g_tn.records_rx != g_last_gds) {
                g_last_gds = g_tn.records_rx;
                flush_5250_screen();
                uart_puts("[GDS RX #");
                uart_hex4((uint16_t)g_tn.records_rx);
                uart_puts("]\r\n");
            }
        }
    }
}

static void render_oia(const char *spd_str, uint32_t beat)
{
    static const uint8_t sw_attr[7] = {
        A_GREEN, A_WHITE, A_RED, A_TURQ, A_YELLOW, A_PINK, A_BLUE
    };
    static const char sw_ch[7] = {'G', 'W', 'R', 'T', 'Y', 'P', 'B'};
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int c, k;

    for (c = 0; c < 80; c++) ram[24 * 80 + c] = CELL(A_WHITE, ' ');
    ram[24 * 80 + 1] = CELL(A_WHITE, 0xA0u);
    put_str(ram, 24, 3, A_YELLOW | A_RI, "G1");
    put_str(ram, 24, 6, A_GREEN, spd_str);
    put_str(ram, 24, 12, A_YELLOW, "RX:");
    put_hex4(ram, 24, 15, A_YELLOW, (uint16_t)g_frames_rx);
    put_str(ram, 24, 20, A_YELLOW, "TX:");
    put_hex4(ram, 24, 23, A_YELLOW, (uint16_t)g_frames_tx);
    put_str(ram, 24, 28, A_TURQ, "GDS:");
    put_hex4(ram, 24, 32, A_TURQ, (uint16_t)g_tn.records_rx);
    put_str(ram, 24, 37, A_PINK, "CR:");
    put_hex2(ram, 24, 40, A_PINK, (uint8_t)g_crc_errs);
    put_str(ram, 24, 43, A_TURQ, "K:");
    put_hex2(ram, 24, 45, A_WHITE, g_last_key);

    for (k = 0; k < 7; k++) {
        ram[24 * 80 + 49 + k * 2] = CELL(sw_attr[k] | A_RI, sw_ch[k]);
        ram[24 * 80 + 50 + k * 2] = CELL(A_WHITE, ' ');
    }
    put_str(ram, 24, 66, A_WHITE, "B:");
    put_hex8(ram, 24, 68, A_WHITE, beat);
}

static void show_phy_line(uint8_t phy_addr, uint16_t phy_id1)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    put_str(ram, 7, 18, A_GREEN,  "                              ");
    put_str(ram, 7, 18, A_YELLOW, "PHY=");
    put_hex2(ram, 7, 22, A_YELLOW, phy_addr);
    put_str(ram, 7, 26, A_YELLOW, "ID1=");
    put_hex4(ram, 7, 30, A_YELLOW, phy_id1);
}

static void init_banner(void)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int i;
    DISP_CTRL(DISP0_BASE)   = DISP_CTRL_OIA_RULE | DISP_CTRL_CURSOR_EN;
    DISP_CURSOR(DISP0_BASE) = 0u;
    for (i = 0; i < 25 * 80; i++) ram[i] = CELL(A_GREEN, ' ');

    put_str(ram, 2, 6, A_WHITE | A_RI, " PANO5250 G1 - SINGLE-HEAD VGA 1280x1024 ");
    put_str(ram, 4, 6, A_TURQ,  "Local IP  : 10.25.50.246   MAC: 02:52:50:00:50:F6");
    put_str(ram, 5, 6, A_TURQ,  "Host S/38 : 10.25.48.233:2333 (IBM-3179-2)");
    put_str(ram, 7, 6, A_GREEN, "PHY Scan  : searching MDIO 0..31...");
    put_str(ram, 9, 6, A_WHITE, "UART Kbd  : 115200 8N1 (E1 TX / E2 RX)");
    put_str(ram, 11, 6, A_YELLOW, "Status    : Waiting for 10/100 MII link...");
}

int main(void)
{
    uint8_t phy_addr = 0u;
    uint16_t phy_id1 = 0xFFFFu;
    int phy_found = 0;
    uint8_t link_up = 0u;
    uint8_t arp_logged = 0u;
    uint8_t tcp_logged = 0u;
    uint32_t last_cyc = 0u, beat = 0u;
    const char *spd_str = "NO-LK";

    UART_DIV = 217u;
    g_ms_last_cyc = TIMER_CYCLES_LO;

    init_banner();
    render_oia(spd_str, 0u);
    uart_puts("\r\nPANO5250 G1 SINGLE-HEAD BOOT\r\n");

    /* Wait for ~42 ms KSZ8721BL hardware reset release plus strap settle */
    delay_ms(55u);

    ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_MII_MODE;
    phy_found = scan_phy(&phy_addr, &phy_id1);
    show_phy_line(phy_addr, phy_id1);
    uart_puts("PHY addr=");
    uart_hex4(phy_addr);
    uart_puts(" ID1=");
    uart_hex4(phy_id1);
    if (phy_found) {
        uart_puts(" BMCR=");
        uart_hex4(mdio_read(phy_addr, 0u));
        uart_puts(" BMSR=");
        uart_hex4(mdio_read(phy_addr, 1u));
        uart_puts(" ANAR=");
        uart_hex4(mdio_read(phy_addr, 4u));
        uart_puts(" LPAR=");
        uart_hex4(mdio_read(phy_addr, 5u));
        uart_puts(" R1F=");
        uart_hex4(mdio_read(phy_addr, 0x1Fu));
    }
    uart_puts("\r\n");

    net_init(&g_net, MY_MAC, MY_IP, eth_tx_cb, NULL);
    ds5250_init(&g_ds, DS_MODEL_3179_2, CP_037);
    tn5250_init(&g_tn, &g_ds, NULL, DEV_NAME, "IBM-3179-2", 37u,
                tn_tx_cb, &g_sock);

    for (;;) {
        uint32_t now = TIMER_CYCLES_LO;
        service_net_and_tn5250();
        poll_uart_kbd();

        if ((now - last_cyc) >= 12500000u) { /* ~0.5 s at 25.000 MHz */
            last_cyc = now;
            beat++;
            TIMER_GPIO_OUT = (beat & 1u) ? 0x02u : 0x04u;

            if (!phy_found) {
                phy_found = scan_phy(&phy_addr, &phy_id1);
                if (phy_found) {
                    show_phy_line(phy_addr, phy_id1);
                    uart_puts("PHY FOUND addr=");
                    uart_hex4(phy_addr);
                    uart_puts(" ID1=");
                    uart_hex4(phy_id1);
                    uart_puts("\r\n");
                }
            } else if (!link_up) {
                uint16_t bmsr = mdio_read(phy_addr, 1u);
                bmsr = mdio_read(phy_addr, 1u);
                if (bmsr & 0x0004u) {
                    uint16_t anar = mdio_read(phy_addr, 4u);
                    uint16_t lpar = mdio_read(phy_addr, 5u);
                    uint16_t r1f  = mdio_read(phy_addr, 0x1Fu);
                    uint16_t common = (uint16_t)(anar & lpar);
                    ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_MII_MODE;
                    spd_str = (common & 0x0180u) ? " 100M" : "  10M";
                    link_up = 1u;
                    uart_puts("LINK UP");
                    uart_puts(spd_str);
                    uart_puts(" BMSR=");
                    uart_hex4(bmsr);
                    uart_puts(" ANAR=");
                    uart_hex4(anar);
                    uart_puts(" LPAR=");
                    uart_hex4(lpar);
                    uart_puts(" R1F=");
                    uart_hex4(r1f);
                    uart_puts("\r\n");
                    if (g_tn.records_rx == 0u) {
                        volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
                        put_str(ram, 11, 18, A_GREEN, "Link UP, sending ARP...            ");
                    }
                }
            } else if (!g_net.peer_valid) {
                (void)net_tx_arp_request(&g_net, HOST_IP);
            } else {
                if (!arp_logged) {
                    arp_logged = 1u;
                    uart_puts("ARP OK\r\n");
                    if (g_tn.records_rx == 0u) {
                        volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
                        put_str(ram, 11, 18, A_GREEN, "ARP OK, connecting TN5250...       ");
                    }
                }
                if (g_sock < 0 || g_net.sockets[g_sock].state == TCP_CLOSED) {
                    g_syn_age = 0u;
                    g_last_gds = 0u;
                    tcp_logged = 0u;
                    tn5250_init(&g_tn, &g_ds, NULL, DEV_NAME, "IBM-3179-2", 37u,
                                tn_tx_cb, &g_sock);
                    g_sock = net_tcp_connect(&g_net, HOST_IP, g_net.peer_mac,
                                             (uint16_t)(LOCAL_PORT + (beat & 0xFFu)),
                                             HOST_PORT);
                } else if (g_net.sockets[g_sock].state == TCP_SYN_SENT) {
                    g_syn_age++;
                    if (g_syn_age >= 6u) {
                        g_net.sockets[g_sock].state = TCP_CLOSED;
                        g_syn_age = 0u;
                    }
                } else {
                    g_syn_age = 0u;
                    if (!tcp_logged && g_net.sockets[g_sock].state == TCP_ESTABLISHED) {
                        tcp_logged = 1u;
                        uart_puts("TCP ESTABLISHED\r\n");
                    }
                }
            }

            if ((beat & 3u) == 0u) {
                uint32_t gpio_in = TIMER_GPIO_IN;
                uart_puts("HB=");
                uart_hex4((uint16_t)beat);
                uart_puts(" ");
                uart_puts(spd_str);
                uart_puts(" RX=");
                uart_hex4((uint16_t)g_frames_rx);
                uart_puts(" TX=");
                uart_hex4((uint16_t)g_frames_tx);
                uart_puts(" GDS=");
                uart_hex4((uint16_t)g_tn.records_rx);
                uart_puts(" IDT=");
                uart_putc((gpio_in & (1u << 17)) ? '1' : '0');
                uart_puts(" PIX=");
                uart_hex4((uint16_t)((gpio_in >> 1) & 0xFFFFu));
                if (phy_found && !link_up) {
                    uart_puts(" BMSR=");
                    uart_hex4(mdio_read(phy_addr, 1u));
                }
                uart_puts("\r\n");
            }

            render_oia(spd_str, beat);
        }
    }
}
