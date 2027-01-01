/* SPDX-License-Identifier: MIT */
/* Pano5250 — Pano Logic G1 Single-Head VGA + 32 MB LPDDR Multi-Session TN5250 */

#include <stddef.h>
#include <stdint.h>
#include "pano5250_hw.h"
#include "pano5250_mem.h"
#include "pano5250_ptcf.h"
#include "pano5250_spi_flash.h"
#include "pano5250_net.h"
#include "pano5250_dhcp.h"
#include "pano5250_ebcdic.h"
#include "pano5250_hid.h"
#include "pano5250_ds5250.h"
#include "pano5250_print.h"
#include "pano5250_tn5250.h"
#include "pano5250_ui.h"
#include "../usb/isp1760_host.h"
#include "../usb/hid_report.h"

#define LPDDR_BSS __attribute__((section(".lpddr_bss")))
#define COLD_TEXT __attribute__((noinline, section(".rotext")))

#define CELL(attr, ch) ((uint32_t)(((uint32_t)(attr) << 8) | (uint8_t)(ch)))

#define A_GREEN   0x00u
#define A_WHITE   0x01u
#define A_RED     0x02u
#define A_TURQ    0x03u
#define A_YELLOW  0x04u
#define A_PINK    0x05u
#define A_BLUE    0x06u
#define A_RI      0x08u

#define NUM_DISP_SESS    4u
#define PR_SESS_IDX      4u
#define LOCAL_PORT_BASE  40525u
#define PRINT_LOCAL_PORT 40600u
#define POST_DURATION_MS 10000u
#define MOUSE_TIMEOUT_MS 3000u

/* Connection stages for display & printer sessions */
#define ST_IDLE          0u
#define ST_BROKER_ARP    1u
#define ST_BROKER_WAIT   2u
#define ST_HOST_ARP      3u
#define ST_TCP_CONN      4u
#define ST_CONNECTED     5u
#define ST_LOST          6u

#define KA_IDLE_TICKS    30u /* 15 s @ 0.5 s tick */
#define KA_ACK_TICKS     10u /*  5 s @ 0.5 s tick */

/* Printer status indicator */
#define PR_ST_OFF        0u
#define PR_ST_WAIT       1u
#define PR_ST_READY      2u
#define PR_ST_BUSY       3u
#define PR_ST_ERR        4u

/* Outbound print spool state */
#define SPOOL_IDLE       0u
#define SPOOL_ARP        1u
#define SPOOL_TCP_CONN   2u
#define SPOOL_SENDING    3u

typedef struct {
    uint8_t  stage;
    uint8_t  wanted;
    uint8_t  stage_ticks;
    uint8_t  syn_age;
    uint8_t  broker_slot;
    uint8_t  activity;
    uint8_t  target_ip[4];
    uint16_t target_port;
    uint8_t  arp_target[4];
    uint8_t  peer_mac[6];
    uint8_t  use_opt224;
    uint16_t local_port;
    int      sock;
    uint32_t last_gds;
    uint32_t reconnect_seq;
    uint32_t ka_rx_seq;
    uint8_t  retry_used;
    uint8_t  ever_conn;
    uint8_t  ka_state;
    uint8_t  ka_ticks;
    char     dev_name[12];
} sess_ctl_t;

extern uint32_t _lpddr_bss_start[];
extern uint32_t _lpddr_bss_end[];

/* Large state in external 32 MB LPDDR (zeroed after calibration in main()) */
LPDDR_BSS static ptcf_config_t   g_cfg;
LPDDR_BSS static net_stack_t     g_net;
LPDDR_BSS static dhcp_broker_t   g_dhcp;
LPDDR_BSS static ds5250_t        g_ds[NUM_DISP_SESS];
LPDDR_BSS static tn5250_client_t g_tn[NUM_DISP_SESS + 1u];
LPDDR_BSS static scs_printer_t   g_pr;
LPDDR_BSS static sess_ctl_t      g_sess[NUM_DISP_SESS];
LPDDR_BSS static sess_ctl_t      g_pr_sess;
LPDDR_BSS static setup_ui_t      g_ui;
LPDDR_BSS static isp_usb_bus_t   g_usb;
LPDDR_BSS static hid_bus_mgr_t   g_hid;
LPDDR_BSS static uint8_t         g_rx_frame[1536];
#ifndef HID_NO_MOUSE
LPDDR_BSS static pano5250_mouse_t g_mouse;
#endif

/* Tiny pre-LPDDR scalars kept in fast BRAM .bss */
static uint8_t         g_lpddr_tap      = 4u;
static uint8_t         g_active_sess    = 0u;
static int8_t          g_broker_owner   = -1;
static uint8_t         g_net_up         = 0u;
static uint8_t         g_link_up        = 0u;
static uint8_t         g_net_dirty      = 0u;
static uint8_t         g_dhcp_active    = 0u;
static uint8_t         g_dhcp_ticks     = 0u;
static uint8_t         g_in_post        = 1u;
static uint8_t         g_in_setup       = 0u;
static uint8_t         g_prev_btn       = 0u;
static uint8_t         g_usb_ok         = 0u;
static uint8_t         g_usb_slots      = 0u;
static const char     *g_spd_str        = "NO-LK";
LPDDR_BSS static uint32_t g_beat;
LPDDR_BSS static uint32_t g_frames_rx;
LPDDR_BSS static uint32_t g_frames_tx;
LPDDR_BSS static uint32_t g_crc_errs;
LPDDR_BSS static uint8_t  g_spool_arp_ip[4];
LPDDR_BSS static uint8_t  g_spool_mac[6];
LPDDR_BSS static uint16_t g_pr_prev_len;
LPDDR_BSS static uint32_t g_pr_last_rx_ms;
static uint8_t         g_prev_crc_stick = 0u;
static uint8_t         g_last_key       = 0u;
static uint8_t         g_caps_lock      = 0u;
static uint8_t         g_ralt_down      = 0u;
static uint8_t         g_ralt_used      = 0u;
static uint8_t         g_esc_state      = 0u; /* 0=idle, 1=ESC, 2=CSI, 3=SS3 */
static uint8_t         g_csi_arg        = 0u;
static uint8_t         g_disp_mode_132  = 0u;
static uint32_t        g_ms_now         = 0u;
static uint32_t        g_ms_last_cyc    = 0u;
static uint8_t         g_pr_status      = PR_ST_OFF;
static uint8_t         g_spool_state    = SPOOL_IDLE;
static uint8_t         g_spool_ticks    = 0u;
static int             g_spool_sock     = -1;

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

__attribute__((noinline)) static void uart_hex(uint32_t v, int digits)
{
    static const char hex[] = "0123456789ABCDEF";
    int i;
    for (i = 0; i < digits; i++) {
        uart_putc(hex[(v >> ((digits - 1 - i) * 4)) & 0xFu]);
    }
}

static void uart_hex2(uint8_t v)  { uart_hex(v, 2); }
static void uart_hex4(uint16_t v) { uart_hex(v, 4); }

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

COLD_TEXT static int lpddr_init_and_calibrate(void)
{
    static const uint32_t pat[4] = {
        0xA55A1234u, 0x5AA55678u, 0x13579BDFu, 0x2468ACE0u
    };
    static const uint8_t taps[7] = { 4u, 3u, 5u, 2u, 6u, 1u, 0u };
    volatile uint32_t *base = (volatile uint32_t *)(uintptr_t)LPDDR_BASE;
    uint32_t lim = 1000000u;
    uint32_t t, i, b;
    int found = 0;

    while (((LPDDR_CSR & LPDDR_CSR_INIT_DONE) == 0u) && (--lim != 0u)) {
    }
    if (lim == 0u) {
        uart_puts("LPDDR INIT TIMEOUT\r\n");
        return -1;
    }

    for (i = 0u; i < 4u; i++) {
        base[i]      = pat[i];
        base[4u + i] = ~pat[i];
    }

    for (t = 0u; t < 7u; t++) {
        uint8_t tap = taps[t];
        int ok = 1;
        LPDDR_CSR = tap;
        for (i = 0u; i < 4u; i++) {
            if (base[i] != pat[i] || base[4u + i] != ~pat[i]) {
                ok = 0;
                break;
            }
        }
        if (ok) {
            g_lpddr_tap = tap;
            found = 1;
            break;
        }
    }
    if (!found) {
        uart_puts("LPDDR CAL FAIL\r\n");
        return -2;
    }

    /* Multi-bank & byte/halfword strobe sanity check at offset 0x20 */
    for (b = 0u; b < 4u; b++) {
        volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)(LPDDR_BASE + (b << 23) + 0x20u);
        *p = 0x5AA50001u ^ (b << 16);
    }
    for (b = 0u; b < 4u; b++) {
        volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)(LPDDR_BASE + (b << 23) + 0x20u);
        if (*p != (0x5AA50001u ^ (b << 16))) {
            uart_puts("LPDDR BANK FAIL\r\n");
            return -3;
        }
    }
    {
        volatile uint32_t *u32 = (volatile uint32_t *)(uintptr_t)(LPDDR_BASE + 0x20u);
        volatile uint16_t *u16 = (volatile uint16_t *)(uintptr_t)(LPDDR_BASE + 0x20u);
        volatile uint8_t  *u8  = (volatile uint8_t  *)(uintptr_t)(LPDDR_BASE + 0x20u);
        *u32 = 0x11223344u;
        u8[0] = 0xAAu;
        u8[2] = 0xBBu;
        if (*u32 != 0x11BB33AAu) {
            uart_puts("LPDDR BYTE FAIL\r\n");
            return -4;
        }
        u16[1] = 0xCCDDu;
        if (*u32 != 0xCCDD33AAu) {
            uart_puts("LPDDR HALF FAIL\r\n");
            return -5;
        }
    }

    /* Verify top-of-Bank-3 runtime stack page before start.S switches sp to 0x41FFFFF0 */
    {
        volatile uint32_t *stk = (volatile uint32_t *)(uintptr_t)0x41FFFFE0u;
        stk[0] = 0xC0DEC0DEu;
        stk[1] = 0x3F213F21u;
        if (stk[0] != 0xC0DEC0DEu || stk[1] != 0x3F213F21u) {
            uart_puts("LPDDR STK FAIL\r\n");
            return -6;
        }
    }

    /* Zero .lpddr_bss only after calibration succeeds */
    {
        uint32_t *p = _lpddr_bss_start;
        while (p < _lpddr_bss_end) *p++ = 0u;
    }

    uart_puts("LPDDR TAP ");
    uart_putc((char)('0' + g_lpddr_tap));
    uart_puts(" 32MB OK\r\n");
    return 0;
}

__attribute__((used, noinline, section(".rotext"))) void lpddr_boot_init(void)
{
    UART_DIV = 217u;
    g_ms_last_cyc = TIMER_CYCLES_LO;
    uart_puts("\r\nG1\r\n");

    if (lpddr_init_and_calibrate() != 0) {
        for (;;) {
            TIMER_GPIO_OUT = 0x01u;
            delay_ms(200u);
            TIMER_GPIO_OUT = 0x00u;
            delay_ms(200u);
        }
    }
}

__attribute__((noinline)) static void put_str_w(volatile uint32_t *ram, int stride, int row, int col, uint8_t attr, const char *s)
{
    int idx = row * stride + col;
    while (*s != '\0' && col < stride) {
        ram[idx++] = CELL(attr, *s++);
        col++;
    }
}

static void put_str(volatile uint32_t *ram, int row, int col, uint8_t attr, const char *s)
{
    put_str_w(ram, 80, row, col, attr, s);
}

static void put_centered(volatile uint32_t *ram, int row, uint8_t attr, const char *s)
{
    int len = (int)strlen(s);
    int col = (len < 80) ? (80 - len) / 2 : 0;
    put_str(ram, row, col, attr, s);
}

static void put_dec2_w(volatile uint32_t *ram, int stride, int row, int col, uint8_t attr, uint8_t v)
{
    ram[row * stride + col]     = CELL(attr, (char)('0' + ((v / 10u) % 10u)));
    ram[row * stride + col + 1] = CELL(attr, (char)('0' + (v % 10u)));
}

__attribute__((noinline)) static void put_hex_w(volatile uint32_t *ram, int stride, int row, int col,
                                                uint8_t attr, uint32_t v, int digits)
{
    static const char hex[] = "0123456789ABCDEF";
    int i;
    for (i = 0; i < digits; i++) {
        ram[row * stride + col + i] = CELL(attr, hex[(v >> ((digits - 1 - i) * 4)) & 0xFu]);
    }
}

static void put_hex2_w(volatile uint32_t *ram, int s, int r, int c, uint8_t a, uint8_t v)  { put_hex_w(ram, s, r, c, a, v, 2); }
static void put_hex4_w(volatile uint32_t *ram, int s, int r, int c, uint8_t a, uint16_t v) { put_hex_w(ram, s, r, c, a, v, 4); }
static void put_hex8_w(volatile uint32_t *ram, int s, int r, int c, uint8_t a, uint32_t v) { put_hex_w(ram, s, r, c, a, v, 8); }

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

COLD_TEXT static int scan_phy(uint8_t *phy_addr_out, uint16_t *phy_id1_out)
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

static void udp_rx_cb(void *ctx, const uint8_t src_ip[4],
                      uint16_t src_port, uint16_t dst_port,
                      const uint8_t *data, uint16_t len)
{
    (void)ctx;
    dhcp_broker_udp_rx(&g_dhcp, &g_net, src_ip, src_port, dst_port, data, len);
}

static int sock_tx_cb(void *ctx, const uint8_t *data, uint16_t len)
{
    int sock = *(int *)ctx;
    if (sock < 0) return -1;
    return (net_tcp_send(&g_net, sock, data, len) >= 0) ? 0 : -1;
}

__attribute__((noinline)) static void poll_eth_rx(void)
{
    uint8_t burst;
    for (burst = 0u; burst < 4u; burst++) {
        uint32_t st = ETH_STATUS;
        uint8_t stick = (uint8_t)((st & 4u) != 0u);
        if (stick && !g_prev_crc_stick) g_crc_errs++;
        g_prev_crc_stick = stick;
        if ((st & 2u) == 0u) break;
        {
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
}

__attribute__((noinline)) static void sync_mouse_hw(void)
{
#ifndef HID_NO_MOUSE
    if (g_mouse.visible && !g_in_post && !g_in_setup) {
        DISP_MOUSE(DISP0_BASE) = DISP_MOUSE_EN |
                                 ((uint32_t)g_mouse.col << 8) |
                                 (uint32_t)g_mouse.row;
    } else {
        DISP_MOUSE(DISP0_BASE) = 0u;
    }
#else
    DISP_MOUSE(DISP0_BASE) = 0u;
#endif
}

static void clear_screen_grid(uint8_t is_132, uint8_t attr)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int total = is_132 ? (28 * 132) : (25 * 80);
    int i;
    for (i = 0; i < total; i++) ram[i] = CELL(attr, ' ');
}

static void apply_ui_settings(void);

COLD_TEXT static void render_post_screen(void)
{
    static const char *const logo[8] = {
        "__######_...._#######_..__#######_..._#######_.",
        "###....###...^.....###..###....###..^......^###",
        "###....###...______###..###....###.._##.....###",
        "###....###.._##^^..###..###....###..###.....###",
        "###..._###..###_...###..###....###...###..._##^",
        "########^....^^######^..###....###....^#####^^.",
        "###............................................",
        "##^............................................"
    };
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int r, c;

    apply_ui_settings();
    DISP_MOUSE(DISP0_BASE) = 0u;
    clear_screen_grid(0u, A_GREEN);

    /* Centered 8-line lowercase "pano" half-block art on lines 4-11 (rows 3-10) */
    for (r = 0; r < 8; r++) {
        const char *line = logo[r];
        for (c = 0; line[c] != '\0'; c++) {
            uint8_t g = (line[c] == '#') ? 0x93u
                      : (line[c] == '_') ? 0x94u
                      : (line[c] == '^') ? 0x95u : 0u;
            if (g != 0u) {
                ram[(3 + r) * 80 + 16 + c] = CELL(A_WHITE, g);
            }
        }
    }

    put_centered(ram, 13, A_GREEN, "3488 Control Program");
    put_centered(ram, 15, A_GREEN, "3488 Gateware is Copyright (c) 2026 David Kuder");
    put_centered(ram, 16, A_GREEN, "Use and duplication permitted under the terms of the MIT license.");
    put_centered(ram, 21, A_TURQ,  "To Conserve Energy And Prolong The Life Of The Display,");
    put_centered(ram, 22, A_TURQ,  "Turn Off The Display Each Day After Use.");
    /* Row 24 (OIA) stays completely blank with horizontal rule above it */
}

__attribute__((noinline)) static void render_oia(void)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    uint8_t idx = g_active_sess;
    ds5250_t *ds = &g_ds[idx];
    sess_ctl_t *sc = &g_sess[idx];
    int cols = g_disp_mode_132 ? 132 : 80;
    int oia_row = g_disp_mode_132 ? 27 : 24;
    int c, i, pos;
    uint8_t connected = (uint8_t)(sc->sock >= 0 && g_net.sockets[sc->sock].state == TCP_ESTABLISHED);

    for (c = 0; c < cols; c++) ram[oia_row * cols + c] = CELL(A_WHITE, ' ');
    ram[oia_row * cols + 1] = CELL(A_WHITE, connected ? 0xA0u : (sc->stage == ST_LOST ? ' ' : '?'));

    if (g_ui.debug_oia) {
        put_str_w(ram, cols, oia_row, 3, A_YELLOW | A_RI, "S");
        ram[oia_row * cols + 4] = CELL(A_YELLOW | A_RI, (char)('1' + idx));
        put_str_w(ram, cols, oia_row, 6, A_GREEN, g_spd_str);
        put_str_w(ram, cols, oia_row, 12, A_YELLOW, "RX:");
        put_hex4_w(ram, cols, oia_row, 15, A_YELLOW, (uint16_t)g_frames_rx);
        put_str_w(ram, cols, oia_row, 20, A_YELLOW, "TX:");
        put_hex4_w(ram, cols, oia_row, 23, A_YELLOW, (uint16_t)g_frames_tx);
        put_str_w(ram, cols, oia_row, 28, A_TURQ, "GDS:");
        put_hex4_w(ram, cols, oia_row, 32, A_TURQ, (uint16_t)g_tn[idx].records_rx);
        put_str_w(ram, cols, oia_row, 37, A_PINK, "CR:");
        put_hex2_w(ram, cols, oia_row, 40, A_PINK, (uint8_t)g_crc_errs);
        put_str_w(ram, cols, oia_row, 43, A_TURQ, "K:");
        put_hex2_w(ram, cols, oia_row, 45, A_WHITE, g_last_key);
        ram[oia_row * cols + 48] = CELL(A_TURQ, 'U');
        ram[oia_row * cols + 49] = CELL(g_usb_slots ? A_GREEN : A_YELLOW, (uint8_t)('0' + (g_usb_slots & 7u)));
        ram[oia_row * cols + 51] = CELL(A_TURQ, 'T');
        ram[oia_row * cols + 52] = CELL(A_GREEN, (uint8_t)('0' + (g_lpddr_tap & 7u)));
        ram[oia_row * cols + 54] = CELL(g_pr_status == PR_ST_READY ? A_GREEN :
                                        (g_pr_status == PR_ST_BUSY ? (A_WHITE | A_RI) :
                                        (g_pr_status == PR_ST_ERR ? (A_RED | A_RI) : A_BLUE)), 'P');
        put_str_w(ram, cols, oia_row, 57, A_WHITE, g_disp_mode_132 ? "132" : " 80");
        put_str_w(ram, cols, oia_row, 62, A_WHITE, "B:");
        put_hex8_w(ram, cols, oia_row, 64, A_WHITE, g_beat);
        put_dec2_w(ram, cols, oia_row, cols - 6, A_WHITE, (uint8_t)(ds->cur_row + 1u));
        ram[oia_row * cols + cols - 4] = CELL(A_WHITE, '/');
        put_dec2_w(ram, cols, oia_row, cols - 3, A_WHITE, (uint8_t)(ds->cur_col + 1u));
        return;
    }

    /* IBM 3488 InfoWindow II Operator Information Area with 4-session + printer strip */
    pos = 3;
    for (i = 0; i < (int)NUM_DISP_SESS; i++) {
        uint8_t s_conn = (uint8_t)(g_sess[i].sock >= 0 && g_net.sockets[g_sess[i].sock].state == TCP_ESTABLISHED);
        uint8_t s_en   = (uint8_t)(g_cfg.profiles[i].enabled != 0u);
        uint8_t attr;
        if (g_sess[i].stage == ST_LOST) {
            attr = (uint8_t)(A_RED | ((i == (int)idx) ? A_RI : 0u));
        } else if (i == (int)idx) {
            attr = (uint8_t)((s_conn ? A_GREEN : (g_sess[i].stage != ST_IDLE ? A_YELLOW : A_WHITE)) | A_RI);
        } else if (!s_en) {
            attr = A_BLUE;
        } else if (s_conn) {
            attr = A_GREEN;
        } else if (g_sess[i].stage != ST_IDLE) {
            attr = A_YELLOW;
        } else {
            attr = A_WHITE;
        }
        ram[oia_row * cols + pos++] = CELL(attr, (char)('1' + i));
        if (g_sess[i].activity && i != (int)idx) {
            ram[oia_row * cols + pos++] = CELL(A_YELLOW, '*');
        } else {
            pos++;
        }
    }
    if (g_pr_status != PR_ST_OFF) {
        uint8_t pa = (g_pr_status == PR_ST_READY) ? A_GREEN :
                     (g_pr_status == PR_ST_BUSY)  ? (A_WHITE | A_RI) :
                     (g_pr_status == PR_ST_ERR)   ? (A_RED | A_RI) : A_YELLOW;
        ram[oia_row * cols + pos + 1] = CELL(pa, 'P');
    }

    if (!g_cfg.profiles[idx].enabled) {
        put_str_w(ram, cols, oia_row, 18, A_YELLOW, "DISABLED - ALT+S SETUP");
    } else if (sc->stage == ST_LOST) {
        ram[oia_row * cols + 18] = CELL(A_WHITE, 'X');
        ram[oia_row * cols + 20] = CELL(A_WHITE, 0xA7u);
    } else if (!connected) {
        ram[oia_row * cols + 18] = CELL(A_WHITE, 0xA1u);
        put_str_w(ram, cols, oia_row, 20, A_WHITE,
                  sc->stage == ST_BROKER_WAIT || sc->stage == ST_BROKER_ARP ? "BROKER" : "SYSTEM");
    } else if (ds->kbd_locked) {
        ram[oia_row * cols + 18] = CELL(A_WHITE, 0xA1u);
        put_str_w(ram, cols, oia_row, 20, A_WHITE, "II");
    }
    if (ds->insert_mode) {
        ram[oia_row * cols + (g_disp_mode_132 ? 60 : 38)] = CELL(A_WHITE, 0xA2u);
    }
    if (ds->msg_wait) {
        ram[oia_row * cols + (g_disp_mode_132 ? 64 : 42)] = CELL(A_WHITE, 0xA4u);
    }
    if (g_caps_lock) {
        put_str_w(ram, cols, oia_row, (g_disp_mode_132 ? 68 : 46), A_WHITE, "CAPS");
    }
    put_dec2_w(ram, cols, oia_row, cols - 6, A_WHITE, (uint8_t)(ds->cur_row + 1u));
    ram[oia_row * cols + cols - 4] = CELL(A_WHITE, '/');
    put_dec2_w(ram, cols, oia_row, cols - 3, A_WHITE, (uint8_t)(ds->cur_col + 1u));
}

static void apply_ui_settings(void)
{
    uint8_t want_132 = (uint8_t)((!g_in_setup && !g_in_post) ? (g_ds[g_active_sess].mode_132 != 0u) : 0u);
    uint8_t eff_vmode = want_132 ? DISP_VMODE_1280X960 : (uint8_t)(g_ui.video_mode & 3u);
    uint32_t ctrl = DISP_CTRL_OIA_RULE |
                    (want_132 ? DISP_CTRL_MODE_132 : 0u) |
                    ((!g_in_setup && !g_in_post) ? DISP_CTRL_CURSOR_EN : 0u) |
                    ((uint32_t)(g_ui.palette & 3u) << DISP_CTRL_PAL_SHIFT) |
                    ((uint32_t)eff_vmode << DISP_CTRL_VMODE_SHIFT) |
                    (g_ui.scanlines ? DISP_CTRL_SCANLINE : 0u) |
                    (g_ui.cursor_blk ? DISP_CTRL_CURSOR_BLK : 0u);
    int i;
    g_disp_mode_132 = want_132;
    DISP_CTRL(DISP0_BASE) = ctrl;
    for (i = 0; i < (int)NUM_DISP_SESS; i++) {
        g_ds[i].codepage = (pano5250_cp_t)(g_ui.codepage_idx % 7u);
    }
    g_pr.codepage = (pano5250_cp_t)(g_ui.codepage_idx % 7u);
    sync_mouse_hw();
}

__attribute__((noinline)) static void flush_5250_screen(void)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    ds5250_t *ds = &g_ds[g_active_sess];
    uint8_t want_132 = (uint8_t)(ds->mode_132 != 0u);
    uint8_t rows, cols, win_active, wr0, wc0, wr1, wc1, btn_count, err_active;
    pano5250_cp_t cp;
    uint16_t i, total, max_total;

    if (want_132 != g_disp_mode_132) {
        apply_ui_settings();
        clear_screen_grid(g_disp_mode_132, A_GREEN);
    }
    rows       = ds->rows;
    cols       = ds->cols;
    cp         = ds->codepage;
    win_active = ds->win_active;
    wr0        = ds->win_r0;
    wc0        = ds->win_c0;
    wr1        = ds->win_r1;
    wc1        = ds->win_c1;
    btn_count  = ds->btn_count;
    err_active = ds->err_active;

    total = (uint16_t)((uint16_t)rows * cols);
    max_total = (uint16_t)(g_disp_mode_132 ? (27u * 132u) : (24u * 80u));
    if (total > max_total) total = max_total;
    for (i = 0u; i < total; i++) {
        ram[i] = ((uint32_t)ds->attr[i] << 8) | pano5250_ebcdic_to_glyph(cp, ds->ebcdic[i]);
    }

    /* Overlay ENPTUI WDSF window border */
    if (win_active && wr0 < wr1 && wc0 < wc1 && wr1 < rows && wc1 < cols) {
        volatile uint32_t *top = ram + (uint16_t)wr0 * cols;
        volatile uint32_t *bot = ram + (uint16_t)wr1 * cols;
        volatile uint32_t *rp  = top + cols;
        uint8_t r, c;
        top[wc0] = CELL(A_BLUE, 0x82u);
        top[wc1] = CELL(A_BLUE, 0x83u);
        bot[wc0] = CELL(A_BLUE, 0x84u);
        bot[wc1] = CELL(A_BLUE, 0x85u);
        for (c = (uint8_t)(wc0 + 1u); c < wc1; c++) {
            top[c] = CELL(A_BLUE, 0x80u);
            bot[c] = CELL(A_BLUE, 0x80u);
        }
        for (r = (uint8_t)(wr0 + 1u); r < wr1; r++, rp += cols) {
            rp[wc0] = CELL(A_BLUE, 0x81u);
            rp[wc1] = CELL(A_BLUE, 0x81u);
        }
    }

    /* Overlay ENPTUI pushbuttons */
    {
        uint8_t bi;
        for (bi = 0u; bi < btn_count; bi++) {
            const ds5250_btn_t *bt = &ds->buttons[bi];
            uint8_t brow = bt->row;
            uint8_t col  = bt->col_start;
            uint8_t cend = bt->col_end;
            uint8_t act  = bt->active;
            if (act && brow < rows) {
                volatile uint32_t *bp = ram + (uint16_t)brow * cols;
                uint8_t li = 0u;
                while (col <= cend && col < cols) {
                    uint8_t ch = (bt->label[li] != '\0') ? (uint8_t)bt->label[li++] : ' ';
                    bp[col++] = CELL(A_TURQ | A_RI, ch);
                }
            }
        }
    }

    /* Error line on bottom data row if active */
    if (err_active) {
        volatile uint32_t *ep = ram + (uint16_t)(rows - 1u) * cols;
        uint8_t c, lim = (cols < 80u) ? cols : 80u;
        for (c = 0u; c < lim; c++) {
            ep[c] = CELL(A_RED | A_RI, pano5250_ebcdic_to_glyph(cp, ds->err_line[c]));
        }
    }

    DISP_CURSOR(DISP0_BASE) = ((uint32_t)ds->cur_col << 8) | (uint32_t)ds->cur_row;
    render_oia();
}

static void repaint_active(void)
{
    apply_ui_settings();
    if (g_tn[g_active_sess].records_rx > 0u) {
        flush_5250_screen();
    } else {
        clear_screen_grid(g_disp_mode_132, A_GREEN);
        DISP_CURSOR(DISP0_BASE) = 0u;
        render_oia();
    }
}

static void sync_live_net_to_ui(void)
{
    memcpy(g_ui.live_ip,   g_net.local_ip, 4);
    memcpy(g_ui.live_mask, g_net.netmask,  4);
    memcpy(g_ui.live_gw,   g_net.gateway,  4);
    memcpy(g_ui.live_dns,  g_net.dns_ip,   4);
    g_ui.broker_active = (uint8_t)(g_ui.dhcp && g_dhcp.opt224_valid);
    memcpy(g_ui.broker_ip, g_dhcp.broker_ip, 4);
    g_ui.broker_port = g_dhcp.broker_port;
}

static void render_setup_screen(void)
{
    apply_ui_settings();
    sync_live_net_to_ui();
    setup_ui_render_mmio(&g_ui, DISP_CELL_RAM(DISP0_BASE));
    g_ui.dirty = 0u;
}

COLD_TEXT static void enter_setup_mode(void)
{
    g_in_post  = 0u;
    g_in_setup = 1u;
    g_ui.exit_req = 0u;
    g_ui.status_kind = 0u;
    g_ui.dirty = 1u;
    render_setup_screen();
    uart_puts("[SETUP ON]\r\n");
}

__attribute__((noinline)) static void drop_sock_and_timers(sess_ctl_t *sc, int idx)
{
    if (sc->sock >= 0) {
        (void)net_tcp_close(&g_net, sc->sock);
        g_net.sockets[sc->sock].state = TCP_CLOSED;
        sc->sock = -1;
    }
    if (g_broker_owner == (int8_t)idx) {
        g_broker_owner = -1;
    }
    sc->stage_ticks = 0u;
    sc->syn_age = 0u;
    sc->ka_state = 0u;
    sc->ka_ticks = 0u;
}

__attribute__((noinline)) static void close_session(sess_ctl_t *sc, int owner_id)
{
    drop_sock_and_timers(sc, owner_id);
    sc->stage = ST_IDLE;
    sc->last_gds = 0u;
    sc->retry_used = 0u;
    sc->ever_conn = 0u;
}

COLD_TEXT static void retry_session(sess_ctl_t *sc)
{
    if (sc->stage == ST_LOST) {
        sc->retry_used = 0u;
        sc->stage = ST_IDLE;
        sc->stage_ticks = 0u;
        sc->syn_age = 0u;
        sc->ka_state = 0u;
        sc->ka_ticks = 0u;
    }
}

__attribute__((noinline)) static void on_session_drop(sess_ctl_t *sc, int idx, uint8_t allow_retry)
{
    drop_sock_and_timers(sc, idx);
    uart_puts("[S");
    uart_putc(idx == (int)PR_SESS_IDX ? 'P' : (char)('1' + idx));
    if (allow_retry && !sc->retry_used && g_link_up) {
        sc->retry_used = 1u;
        sc->stage = ST_IDLE;
        uart_puts(" RETRY]\r\n");
    } else {
        sc->stage = ST_LOST;
        if (idx < (int)NUM_DISP_SESS) {
            g_ds[idx].kbd_locked = 1u;
        } else {
            g_pr_status = PR_ST_ERR;
        }
        uart_puts(" LOST]\r\n");
    }
}

static int str_eq(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) { a++; b++; }
    return (*a == *b);
}

COLD_TEXT static void apply_profile_changes(void)
{
    int i;
    uint8_t net_changed = 0u;

    if ((g_ui.dhcp != (g_cfg.use_dhcp != 0u)) ||
        memcmp(g_ui.static_ip, g_cfg.static_ip, 4) != 0 ||
        memcmp(g_ui.netmask,   g_cfg.netmask,   4) != 0 ||
        memcmp(g_ui.gateway,   g_cfg.gateway,   4) != 0 ||
        memcmp(g_ui.dns_ip,    g_cfg.dns_ip,    4) != 0) {
        net_changed = 1u;
    }
    for (i = 0; i < (int)NUM_DISP_SESS; i++) {
        if (g_ui.sess_enabled[i] != (g_cfg.profiles[i].enabled != 0u) ||
            memcmp(g_ui.sess_host_ip[i], g_cfg.profiles[i].host_ip, 4) != 0 ||
            g_ui.sess_host_port[i] != g_cfg.profiles[i].host_port ||
            g_ui.sess_mode_132[i] != PTCF_PROF_132_GET(&g_cfg, (uint8_t)i) ||
            !str_eq(g_ui.sess_devname[i], g_cfg.profiles[i].devname)) {
            close_session(&g_sess[i], i);
        }
    }
    if (g_ui.pr_enabled != (g_cfg.profiles[PR_SESS_IDX].enabled != 0u) ||
        memcmp(g_ui.pr_host_ip, g_cfg.profiles[PR_SESS_IDX].host_ip, 4) != 0 ||
        g_ui.pr_host_port != g_cfg.profiles[PR_SESS_IDX].host_port ||
        g_ui.print_mode != (g_cfg.profiles[PR_SESS_IDX].print_mode != 0u) ||
        memcmp(g_ui.pr_ip, g_cfg.profiles[PR_SESS_IDX].print_ip, 4) != 0 ||
        g_ui.pr_port != g_cfg.profiles[PR_SESS_IDX].print_port ||
        !str_eq(g_ui.pr_devname, g_cfg.profiles[PR_SESS_IDX].devname) ||
        !str_eq(g_ui.pr_queue, g_cfg.profiles[PR_SESS_IDX].print_queue)) {
        close_session(&g_pr_sess, (int)PR_SESS_IDX);
        if (g_spool_sock >= 0) {
            (void)net_tcp_close(&g_net, g_spool_sock);
            g_spool_sock = -1;
        }
        g_spool_state = SPOOL_IDLE;
        g_pr_status = g_ui.pr_enabled ? PR_ST_WAIT : PR_ST_OFF;
    }

    setup_ui_sync_to_ptcf(&g_ui, &g_cfg);
    if (net_changed) g_net_dirty = 1u;
    g_pr_sess.wanted = (uint8_t)(g_cfg.profiles[PR_SESS_IDX].enabled != 0u);
    g_pr_status = g_pr_sess.wanted ? PR_ST_WAIT : PR_ST_OFF;
}

COLD_TEXT static void exit_setup_mode(void)
{
    int i;
    g_in_post  = 0u;
    g_in_setup = 0u;
    g_ui.edit_active = 0u;
    g_ui.exit_req = 0u;
    apply_profile_changes();
    for (i = 0; i < (int)NUM_DISP_SESS; i++) {
        if (g_cfg.profiles[i].enabled) retry_session(&g_sess[i]);
    }
    if (g_cfg.profiles[PR_SESS_IDX].enabled) retry_session(&g_pr_sess);
    repaint_active();
    uart_puts("[SETUP OFF]\r\n");
}

COLD_TEXT static void save_setup_to_flash(void)
{
    int rc;
    apply_profile_changes();
    rc = spi_flash_save_ptcf(G1_PTCF_FLASH_OFFSET, &g_cfg, g_rx_frame, sizeof(g_rx_frame));
    if (rc == 0) {
        g_ui.status_kind = 1u;
        uart_puts("[FLASH SAVED]\r\n");
    } else {
        g_ui.status_kind = 2u;
        uart_puts("[FLASH ERR ");
        uart_hex2((uint8_t)(-rc));
        uart_puts("]\r\n");
    }
}

static void handle_setup_key(setup_key_t sk)
{
    setup_ui_handle_key(&g_ui, sk);
    if (g_ui.save_req) {
        g_ui.save_req = 0u;
        save_setup_to_flash();
    }
    if (g_ui.exit_req) {
        exit_setup_mode();
    } else {
        render_setup_screen();
    }
}

static void switch_session(uint8_t idx)
{
    idx = (uint8_t)(idx & 3u);
    g_active_sess = idx;
    g_sess[idx].activity = 0u;
    if (g_cfg.profiles[idx].enabled) {
        g_sess[idx].wanted = 1u;
        retry_session(&g_sess[idx]);
    }
    uart_puts("[SESS ");
    uart_putc((char)('1' + idx));
    uart_puts("]\r\n");
    if (!g_in_setup && !g_in_post) {
        repaint_active();
    }
}

static void cycle_next_session(void)
{
    uint8_t i;
    for (i = 1u; i <= NUM_DISP_SESS; i++) {
        uint8_t cand = (uint8_t)((g_active_sess + i) & 3u);
        if (g_cfg.profiles[cand].enabled) {
            switch_session(cand);
            return;
        }
    }
    switch_session((uint8_t)((g_active_sess + 1u) & 3u));
}

static void dispatch_key_event(pano5250_key_event_t ev)
{
    int mdt_len;
    sess_ctl_t *sc = &g_sess[g_active_sess];
    if (ev.kind == KEY_ACT_NONE) return;
#ifndef HID_NO_MOUSE
    if (g_mouse.visible) {
        pano5250_mouse_hide(&g_mouse);
        sync_mouse_hw();
    }
#endif
    if (g_in_post == 2u) {
        if (!(ev.kind == KEY_ACT_AID && ev.value == AID_PF1)) {
            g_in_post = 0u;
            render_setup_screen();
        }
        return;
    }
    if (ev.kind == KEY_ACT_SETUP) {
        if (g_in_setup) exit_setup_mode();
        else enter_setup_mode();
        return;
    }
    if (g_in_post) return;
    if (g_in_setup) {
        setup_key_t sk = SETUP_KEY_NONE;
        if (g_ui.edit_active) {
            if (ev.kind == KEY_ACT_CHAR) {
                setup_ui_handle_char(&g_ui, (char)ev.value);
                render_setup_screen();
                return;
            }
            if (ev.kind == KEY_ACT_BACKSPACE) sk = SETUP_KEY_BACKSPACE;
            else if (ev.kind == KEY_ACT_ATTN) sk = SETUP_KEY_ESC;
            else if (ev.kind == KEY_ACT_AID && ev.value == AID_ENTER) sk = SETUP_KEY_ENTER;
            if (sk != SETUP_KEY_NONE) handle_setup_key(sk);
            return;
        }
        if (ev.kind == KEY_ACT_UP) sk = SETUP_KEY_UP;
        else if (ev.kind == KEY_ACT_DOWN) sk = SETUP_KEY_DOWN;
        else if (ev.kind == KEY_ACT_LEFT) sk = SETUP_KEY_LEFT;
        else if (ev.kind == KEY_ACT_RIGHT) sk = SETUP_KEY_RIGHT;
        else if (ev.kind == KEY_ACT_BACKSPACE || ev.kind == KEY_ACT_ATTN) sk = SETUP_KEY_ESC;
        else if (ev.kind == KEY_ACT_AID && ev.value == AID_ENTER) sk = SETUP_KEY_ENTER;
        else if (ev.kind == KEY_ACT_AID && ev.value == AID_PF1) {
            g_in_post = 2u;
            render_post_screen();
            return;
        }
        else if (ev.kind == KEY_ACT_AID && ev.value == (uint8_t)(AID_PF1 + 2u)) sk = SETUP_KEY_F3_EXIT;
        else if (ev.kind == KEY_ACT_AID && ev.value == (uint8_t)(AID_PF1 + 9u)) sk = SETUP_KEY_F10_SAVE;
        else if (ev.kind == KEY_ACT_CHAR) {
            if (ev.value == ' ') {
                sk = SETUP_KEY_ENTER;
            } else if (ev.value == 'q' || ev.value == 'Q') {
                sk = SETUP_KEY_ESC;
            } else if ((ev.value == 'v' || ev.value == 'V') && g_ui.page == SETUP_PAGE_MAIN) {
                sk = SETUP_KEY_VIDEO_CYCLE;
            } else if (ev.value >= '1' && ev.value <= '6' && g_ui.page == SETUP_PAGE_MAIN) {
                g_ui.cursor_item = (uint8_t)(ev.value - '1');
                sk = SETUP_KEY_ENTER;
            }
        }
        if (sk != SETUP_KEY_NONE) {
            handle_setup_key(sk);
        }
        return;
    }

    if (ev.kind == KEY_ACT_SESS_JUMP) {
        if (ev.value < NUM_DISP_SESS) switch_session(ev.value);
        return;
    }
    if (ev.kind == KEY_ACT_SESS_NEXT) {
        cycle_next_session();
        return;
    }
    if (sc->stage == ST_LOST) {
        if (ev.kind == KEY_ACT_RESET) {
            retry_session(sc);
            render_oia();
        }
        return;
    }

    mdt_len = ds5250_handle_key(&g_ds[g_active_sess], ev, g_rx_frame, 450u);
    if (g_tn[g_active_sess].records_rx > 0u) {
        flush_5250_screen();
    }
    if (mdt_len > 0 && sc->sock >= 0 && g_net.sockets[sc->sock].state == TCP_ESTABLISHED) {
        (void)tn5250_send_gds(&g_tn[g_active_sess], 0x03u, g_rx_frame, (uint16_t)mdt_len);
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
            } else if (b >= '1' && b <= '4') {
                g_esc_state = 0u;
                ev.kind = KEY_ACT_SESS_JUMP;
                ev.value = (uint8_t)(b - '1');
            } else if (b == 'j' || b == 'J') {
                g_esc_state = 0u;
                ev.kind = KEY_ACT_SESS_NEXT;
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
                else if (b == '~' && g_csi_arg == 21u) { ev.kind = KEY_ACT_AID; ev.value = (uint8_t)(AID_PF1 + 9u); }
                else if (b == '~' && g_csi_arg == 24u) { ev.kind = KEY_ACT_SETUP; }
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
        } else if (b == 0x13u) { /* Ctrl+S */
            ev.kind = KEY_ACT_SETUP;
        } else if (b == 0x03u) { /* Ctrl+C */
            ev.kind = KEY_ACT_ATTN;
        } else if (b >= 0x20u && b <= 0x7Eu) {
            ev.kind = KEY_ACT_CHAR;
            ev.value = b;
        }

        if (ev.kind != KEY_ACT_NONE) {
            dispatch_key_event(ev);
        }
    }
}

static void on_usb_hid_event(void *ctx, uint8_t slot, const hid_decoded_evt_t *ev)
{
    (void)ctx;
    (void)slot;
    if (ev->type == HID_EVT_KEY) {
        if (ev->usage == 0xE6u) { /* Right-Alt tap cycles sessions */
            if (ev->down) {
                if (!g_ralt_down) {
                    g_ralt_down = 1u;
                    g_ralt_used = 0u;
                }
            } else if (g_ralt_down) {
                g_ralt_down = 0u;
                if (!g_ralt_used && !g_in_setup && !g_in_post) {
                    cycle_next_session();
                }
            }
            return;
        }
        if (ev->down && !ev->is_mod && g_ralt_down) {
            g_ralt_used = 1u;
        }
        if (ev->down && (!ev->is_mod || ev->usage == 0xE4u)) {
            uint8_t mods = ev->mods;
            pano5250_key_event_t kev;
            if (ev->usage == 0x39u) {
                g_caps_lock ^= 1u;
                if (!g_in_setup && !g_in_post) render_oia();
                return;
            }
            if (g_caps_lock && ev->usage >= 0x04u && ev->usage <= 0x1Du) {
                mods ^= HID_MOD_LSHIFT;
            }
            kev = pano5250_hid_translate(g_ui.kbd_122, mods, ev->usage);
            g_last_key = ev->usage;
            if (kev.kind != KEY_ACT_NONE) {
                dispatch_key_event(kev);
            }
        }
    }
#ifndef HID_NO_MOUSE
    else if (ev->type == HID_EVT_MOUSE && !g_in_post && !g_in_setup) {
        if (ev->is_abs) {
            pano5250_mouse_set_abs(&g_mouse, (uint16_t)ev->dx, (uint16_t)ev->dy,
                                   ev->buttons, 0u, g_disp_mode_132);
        } else {
            pano5250_mouse_update(&g_mouse, (int8_t)ev->dx, (int8_t)ev->dy,
                                  ev->buttons, 0u, g_disp_mode_132);
        }
        pano5250_mouse_show(&g_mouse, timer_ms());
        sync_mouse_hw();
        if (g_mouse.left_click) {
            sess_ctl_t *sc = &g_sess[g_active_sess];
            int mdt_len = ds5250_handle_mouse_click(&g_ds[g_active_sess], g_mouse.row, g_mouse.col,
                                                    g_rx_frame, 256u);
            if (g_tn[g_active_sess].records_rx > 0u) flush_5250_screen();
            if (mdt_len > 0 && sc->sock >= 0 && g_net.sockets[sc->sock].state == TCP_ESTABLISHED) {
                (void)tn5250_send_gds(&g_tn[g_active_sess], 0x03u, g_rx_frame, (uint16_t)mdt_len);
            }
        }
    }
#endif
}

__attribute__((noinline)) static void service_printer_spool(uint32_t ms)
{
    const ptcf_profile_t *pp = &g_cfg.profiles[PR_SESS_IDX];
    if (!pp->enabled) {
        g_pr_status = PR_ST_OFF;
        return;
    }
    if (g_pr.text_len != g_pr_prev_len) {
        g_pr_prev_len   = g_pr.text_len;
        g_pr_last_rx_ms = ms;
    }

    if (g_spool_state == SPOOL_IDLE) {
        uint8_t has_ip = (uint8_t)(pp->print_ip[0] | pp->print_ip[1] | pp->print_ip[2] | pp->print_ip[3]);
        if (g_pr.text_len > 0u && has_ip && (uint32_t)(ms - g_pr_last_rx_ms) >= 500u) {
            net_next_hop(&g_net, pp->print_ip, g_spool_arp_ip);
            g_spool_ticks = 0u;
            g_spool_state = SPOOL_ARP;
            g_pr_status   = PR_ST_BUSY;
        } else {
            g_pr_status = (g_pr_sess.stage == ST_CONNECTED) ? PR_ST_READY : PR_ST_WAIT;
        }
        return;
    }

    if (g_spool_state == SPOOL_ARP) {
        if (net_arp_lookup(&g_net, g_spool_arp_ip, g_spool_mac) == 0) {
            uint16_t pport = pp->print_port ? pp->print_port : (pp->print_mode ? 9100u : 515u);
            g_spool_sock = net_tcp_connect(&g_net, pp->print_ip, g_spool_mac,
                                           (uint16_t)(PRINT_LOCAL_PORT + (g_beat & 0x3Fu)), pport);
            g_spool_ticks = 0u;
            g_spool_state = (g_spool_sock >= 0) ? SPOOL_TCP_CONN : SPOOL_IDLE;
        } else if ((g_spool_ticks++ & 3u) == 0u) {
            (void)net_tx_arp_request(&g_net, g_spool_arp_ip);
        }
        if (g_spool_ticks >= 20u) {
            g_pr_status = PR_ST_ERR;
            g_spool_state = SPOOL_IDLE;
        }
        return;
    }

    if (g_spool_state == SPOOL_TCP_CONN) {
        if (g_spool_sock < 0 || g_net.sockets[g_spool_sock].state == TCP_CLOSED) {
            g_pr_status = PR_ST_ERR;
            g_spool_sock = -1;
            g_spool_state = SPOOL_IDLE;
        } else if (g_net.sockets[g_spool_sock].state == TCP_ESTABLISHED) {
            int rc = scs_print_flush_job(&g_pr);
            if (pp->print_mode) { /* Raw TCP 9100 done on send */
                (void)net_tcp_close(&g_net, g_spool_sock);
                g_spool_sock = -1;
                g_pr_prev_len = 0u;
                g_spool_state = SPOOL_IDLE;
                g_pr_status = (rc == 0) ? PR_ST_READY : PR_ST_ERR;
            } else {
                g_spool_ticks = 0u;
                g_spool_state = SPOOL_SENDING;
            }
        } else if (++g_spool_ticks >= 20u) {
            (void)net_tcp_close(&g_net, g_spool_sock);
            g_spool_sock = -1;
            g_pr_status = PR_ST_ERR;
            g_spool_state = SPOOL_IDLE;
        }
        return;
    }

    if (g_spool_state == SPOOL_SENDING) {
        if (g_spool_sock >= 0) {
            int n = net_tcp_recv(&g_net, g_spool_sock, g_rx_frame, (uint16_t)sizeof(g_rx_frame));
            if (n > 0) {
                int rc = scs_print_lpr_on_rx(&g_pr, g_rx_frame, (uint16_t)n);
                if (rc != 0) {
                    (void)net_tcp_close(&g_net, g_spool_sock);
                    g_spool_sock = -1;
                    g_pr_prev_len = g_pr.text_len;
                    g_spool_state = SPOOL_IDLE;
                    g_pr_status = (rc > 0) ? PR_ST_READY : PR_ST_ERR;
                }
            } else if (g_net.sockets[g_spool_sock].state == TCP_CLOSED) {
                g_spool_sock = -1;
                g_pr_prev_len = g_pr.text_len;
                g_spool_state = SPOOL_IDLE;
            }
        }
    }
}

static void service_net_and_tn5250(uint32_t ms)
{
    int i;
    poll_eth_rx();
    for (i = 0; i < (int)NUM_DISP_SESS; i++) {
        sess_ctl_t *sc = &g_sess[i];
        if (sc->sock >= 0 && g_net.sockets[sc->sock].state == TCP_ESTABLISHED) {
            int n = net_tcp_recv(&g_net, sc->sock, g_rx_frame, (uint16_t)sizeof(g_rx_frame));
            if (n > 0) {
                tn5250_rx(&g_tn[i], g_rx_frame, (uint16_t)n);
                if (g_tn[i].records_rx != sc->last_gds) {
                    sc->last_gds = g_tn[i].records_rx;
                    if (i == (int)g_active_sess) {
                        if (!g_in_setup && !g_in_post) flush_5250_screen();
                    } else {
                        sc->activity = 1u;
                    }
                    uart_puts("[S");
                    uart_putc((char)('1' + i));
                    uart_puts(" GDS ");
                    uart_hex4((uint16_t)g_tn[i].records_rx);
                    uart_puts("]\r\n");
                }
            }
        }
    }
    if (g_pr_sess.sock >= 0 && g_net.sockets[g_pr_sess.sock].state == TCP_ESTABLISHED) {
        int n = net_tcp_recv(&g_net, g_pr_sess.sock, g_rx_frame, (uint16_t)sizeof(g_rx_frame));
        if (n > 0) {
            tn5250_rx(&g_tn[PR_SESS_IDX], g_rx_frame, (uint16_t)n);
        }
    }
    service_printer_spool(ms);
}

COLD_TEXT static void reset_network_state(void)
{
    int i;
    for (i = 0; i < (int)NUM_DISP_SESS; i++) {
        g_sess[i].sock = -1;
        g_sess[i].stage = ST_IDLE;
        g_sess[i].stage_ticks = 0u;
        g_sess[i].syn_age = 0u;
        g_sess[i].last_gds = 0u;
        g_sess[i].retry_used = 0u;
        g_sess[i].ever_conn = 0u;
        g_sess[i].ka_state = 0u;
        g_sess[i].ka_ticks = 0u;
        g_sess[i].broker_slot = (uint8_t)i;
        g_sess[i].local_port = (uint16_t)(LOCAL_PORT_BASE + i);
        g_sess[i].wanted = (uint8_t)((i == 0) ? (g_cfg.profiles[0].enabled != 0u) : 0u);
    }
    g_pr_sess.sock = -1;
    g_pr_sess.stage = ST_IDLE;
    g_pr_sess.stage_ticks = 0u;
    g_pr_sess.syn_age = 0u;
    g_pr_sess.retry_used = 0u;
    g_pr_sess.ever_conn = 0u;
    g_pr_sess.ka_state = 0u;
    g_pr_sess.ka_ticks = 0u;
    g_pr_sess.broker_slot = PR_SESS_IDX;
    g_pr_sess.local_port = (uint16_t)(LOCAL_PORT_BASE + PR_SESS_IDX);
    g_pr_sess.wanted = (uint8_t)(g_cfg.profiles[PR_SESS_IDX].enabled != 0u);
    g_pr_status = g_pr_sess.wanted ? PR_ST_WAIT : PR_ST_OFF;
    g_spool_sock = -1;
    g_spool_state = SPOOL_IDLE;
    g_broker_owner = -1;
    g_net_dirty = 0u;
    g_dhcp_ticks = 0u;

    if (g_cfg.use_dhcp) {
        static const uint8_t zero_ip[4] = {0u, 0u, 0u, 0u};
        net_init(&g_net, g_cfg.mac_addr, zero_ip, eth_tx_cb, NULL);
        g_net.udp_cb = udp_rx_cb;
        dhcp_broker_init(&g_dhcp, 0x52500001u ^ TIMER_CYCLES_LO);
        g_net_up = 0u;
        g_dhcp_active = 1u;
    } else {
        net_init(&g_net, g_cfg.mac_addr, g_cfg.static_ip, eth_tx_cb, NULL);
        memcpy(g_net.netmask, g_cfg.netmask, 4);
        memcpy(g_net.gateway, g_cfg.gateway, 4);
        memcpy(g_net.dns_ip,  g_cfg.dns_ip,  4);
        g_net.udp_cb = udp_rx_cb;
        memset(&g_dhcp, 0, sizeof(g_dhcp));
        g_dhcp_active = 0u;
        g_net_up = 1u;
    }
}

__attribute__((noinline)) static void step_one_session(sess_ctl_t *sc, int idx)
{
    const ptcf_profile_t *prof = &g_cfg.profiles[idx];
    uint8_t is_printer = (uint8_t)(idx == (int)PR_SESS_IDX);

    if (!prof->enabled || !sc->wanted) {
        if (sc->stage != ST_IDLE) close_session(sc, idx);
        return;
    }
    if (sc->stage == ST_LOST) {
        return;
    }

    if (sc->stage == ST_IDLE) {
        sc->use_opt224 = (uint8_t)(idx == 0 && g_cfg.use_dhcp && g_dhcp.opt224_valid);
        if (sc->use_opt224 || prof->host_port == BROKER_DEFAULT_PORT) {
            if (g_broker_owner != -1) return; /* Wait for broker lock */
            g_broker_owner = (int8_t)idx;
            if (sc->use_opt224) {
                memcpy(sc->target_ip, g_dhcp.broker_ip, 4);
                sc->target_port = g_dhcp.broker_port;
            } else {
                memcpy(sc->target_ip, prof->host_ip, 4);
                sc->target_port = BROKER_DEFAULT_PORT;
            }
            net_next_hop(&g_net, sc->target_ip, sc->arp_target);
            sc->stage_ticks = 0u;
            sc->stage = ST_BROKER_ARP;
        } else {
            memcpy(sc->target_ip, prof->host_ip, 4);
            sc->target_port = prof->host_port ? prof->host_port : 2323u;
            net_next_hop(&g_net, sc->target_ip, sc->arp_target);
            sc->stage_ticks = 0u;
            sc->stage = ST_HOST_ARP;
        }
        return;
    }

    if (sc->stage == ST_BROKER_ARP) {
        if (net_arp_lookup(&g_net, sc->arp_target, sc->peer_mac) == 0) {
            memcpy(g_dhcp.broker_ip, sc->target_ip, 4);
            g_dhcp.broker_port = sc->target_port;
            g_dhcp.broker_state = BROKER_ST_IDLE;
            g_dhcp.broker_retries = 0u;
            sc->stage_ticks = 0u;
            (void)broker_tx_alloc(&g_dhcp, &g_net, sc->peer_mac, sc->broker_slot);
            sc->stage = ST_BROKER_WAIT;
        } else {
            (void)net_tx_arp_request(&g_net, sc->arp_target);
            if (++sc->stage_ticks >= 10u) {
                g_broker_owner = -1;
                memcpy(sc->target_ip, prof->host_ip, 4);
                sc->target_port = (prof->host_port == BROKER_DEFAULT_PORT) ? 23u : prof->host_port;
                net_next_hop(&g_net, sc->target_ip, sc->arp_target);
                sc->stage_ticks = 0u;
                sc->stage = ST_HOST_ARP;
            }
        }
        return;
    }

    if (sc->stage == ST_BROKER_WAIT) {
        if (g_dhcp.broker_state == BROKER_ST_OK) {
            uart_puts("[S");
            uart_putc((char)('1' + idx));
            uart_puts(" BRK OK]\r\n");
            memcpy(sc->target_ip, g_dhcp.broker_ip, 4);
            sc->target_port = g_dhcp.alloc_port;
            memcpy(sc->dev_name, g_dhcp.alloc_lu, 11);
            sc->dev_name[11] = '\0';
            g_broker_owner = -1;
            sc->stage_ticks = 0u;
            sc->stage = ST_TCP_CONN;
        } else if (g_dhcp.broker_state == BROKER_ST_FAIL || g_dhcp.broker_retries >= 4u) {
            uart_puts("[S");
            uart_putc((char)('1' + idx));
            uart_puts(" BRK FB]\r\n");
            g_broker_owner = -1;
            memcpy(sc->target_ip, prof->host_ip, 4);
            sc->target_port = (prof->host_port == BROKER_DEFAULT_PORT) ? 23u : prof->host_port;
            net_next_hop(&g_net, sc->target_ip, sc->arp_target);
            sc->stage_ticks = 0u;
            sc->stage = ST_HOST_ARP;
        } else if ((++sc->stage_ticks & 3u) == 0u) {
            (void)broker_tx_alloc(&g_dhcp, &g_net, sc->peer_mac, sc->broker_slot);
        }
        return;
    }

    if (sc->stage == ST_HOST_ARP) {
        if (net_arp_lookup(&g_net, sc->arp_target, sc->peer_mac) == 0) {
            sc->stage_ticks = 0u;
            sc->stage = ST_TCP_CONN;
        } else {
            (void)net_tx_arp_request(&g_net, sc->arp_target);
            if (++sc->stage_ticks >= 10u) {
                on_session_drop(sc, idx, 1u);
            }
        }
        return;
    }

    if (sc->stage == ST_TCP_CONN) {
        if (sc->sock < 0) {
            const char *dev = sc->dev_name[0] ? sc->dev_name : (prof->devname[0] ? prof->devname : "PANO");
            sc->syn_age = 0u;
            sc->last_gds = 0u;
            sc->reconnect_seq++;
            if (is_printer) {
                scs_print_init(&g_pr, (pano5250_cp_t)(g_cfg.codepage % 7u),
                               prof->print_mode ? PRINT_MODE_RAW_9100 : PRINT_MODE_LPR_515,
                               prof->print_queue, sock_tx_cb, &g_spool_sock);
                tn5250_init(&g_tn[PR_SESS_IDX], NULL, &g_pr, dev, "IBM-3812-1",
                            pano5250_cp_ccsid((pano5250_cp_t)(g_cfg.codepage % 7u)),
                            sock_tx_cb, &sc->sock);
            } else {
                uint8_t want_132 = (uint8_t)(sc->target_port != 2323u && PTCF_PROF_132_GET(&g_cfg, (uint8_t)idx));
                if (!sc->ever_conn) {
                    ds5250_init(&g_ds[idx], want_132 ? DS_MODEL_3477_FC : DS_MODEL_3179_2,
                                (pano5250_cp_t)(g_cfg.codepage % 7u));
                }
                tn5250_init(&g_tn[idx], &g_ds[idx], NULL, dev,
                            want_132 ? "IBM-3477-FC" : "IBM-3179-2",
                            pano5250_cp_ccsid((pano5250_cp_t)(g_cfg.codepage % 7u)),
                            sock_tx_cb, &sc->sock);
            }
            sc->sock = net_tcp_connect(&g_net, sc->target_ip, sc->peer_mac,
                                       (uint16_t)(sc->local_port + ((sc->reconnect_seq & 0x0Fu) << 4)),
                                       sc->target_port);
        } else if (g_net.sockets[sc->sock].state == TCP_CLOSED) {
            sc->sock = -1;
            on_session_drop(sc, idx, 1u);
        } else if (g_net.sockets[sc->sock].state == TCP_SYN_SENT) {
            if (++sc->syn_age >= 10u) {
                g_net.sockets[sc->sock].state = TCP_CLOSED;
                sc->sock = -1;
                on_session_drop(sc, idx, 1u);
            }
        } else if (g_net.sockets[sc->sock].state == TCP_ESTABLISHED) {
            sc->stage = ST_CONNECTED;
            sc->retry_used = 0u;
            sc->ever_conn = 1u;
            sc->syn_age = 0u;
            sc->ka_state = 0u;
            sc->ka_ticks = 0u;
            sc->ka_rx_seq = g_net.sockets[sc->sock].rx_seq;
            if (is_printer) g_pr_status = PR_ST_READY;
        }
        return;
    }

    if (sc->stage == ST_CONNECTED) {
        uint32_t cur_seq;
        if (sc->sock < 0 || g_net.sockets[sc->sock].state != TCP_ESTABLISHED) {
            on_session_drop(sc, idx, 1u);
            return;
        }
        cur_seq = g_net.sockets[sc->sock].rx_seq;
        if (cur_seq != sc->ka_rx_seq) {
            sc->ka_rx_seq = cur_seq;
            sc->ka_state = 0u;
            sc->ka_ticks = 0u;
        } else if (sc->ka_state == 0u) {
            if (++sc->ka_ticks >= KA_IDLE_TICKS) {
                (void)net_tcp_keepalive(&g_net, sc->sock);
                sc->ka_state = 1u;
                sc->ka_ticks = 0u;
            }
        } else if (++sc->ka_ticks >= KA_ACK_TICKS) {
            on_session_drop(sc, idx, 1u);
        }
    }
}

static void step_connection_fsm(void)
{
    int i;
    if (g_net_dirty) {
        reset_network_state();
    }
    if (!g_net_up) {
        if (g_dhcp_active && g_dhcp.state == DHCP_ST_BOUND) {
            uart_puts("DHCP OK\r\n");
            if (g_dhcp.opt224_valid) uart_puts("OPT224 OK\r\n");
            g_dhcp_active = 0u;
            g_net_up = 1u;
        } else if ((g_dhcp_ticks & 3u) == 0u) {
            if (g_dhcp.retries >= 8u) {
                uart_puts("DHCP FALLBACK\r\n");
                memcpy(g_net.local_ip, g_cfg.static_ip, 4);
                memcpy(g_net.netmask,  g_cfg.netmask,   4);
                memcpy(g_net.gateway,  g_cfg.gateway,   4);
                memcpy(g_net.dns_ip,   g_cfg.dns_ip,    4);
                g_dhcp_active = 0u;
                g_net_up = 1u;
            } else {
                (void)dhcp_tx_discover(&g_dhcp, &g_net);
            }
        }
        g_dhcp_ticks++;
        return;
    }

    for (i = 0; i < (int)NUM_DISP_SESS; i++) {
        step_one_session(&g_sess[i], i);
    }
    step_one_session(&g_pr_sess, (int)PR_SESS_IDX);
}

COLD_TEXT static void ensure_multi_profile_defaults(void)
{
    int i;
    if (g_cfg.profiles[1].devname[0] == '\0' &&
        g_cfg.profiles[2].devname[0] == '\0' &&
        g_cfg.profiles[3].devname[0] == '\0') {
        for (i = 1; i < 4; i++) {
            g_cfg.profiles[i].enabled    = 1u;
            g_cfg.profiles[i].is_printer = 0u;
            memcpy(g_cfg.profiles[i].host_ip, g_cfg.profiles[0].host_ip, 4);
            g_cfg.profiles[i].host_port  = BROKER_DEFAULT_PORT;
            memcpy(g_cfg.profiles[i].devname, "DSP00", 6);
            g_cfg.profiles[i].devname[4] = (char)('1' + i);
        }
        if (g_cfg.profiles[4].devname[0] == '\0') {
            g_cfg.profiles[4].enabled    = 0u;
            g_cfg.profiles[4].is_printer = 1u;
            memcpy(g_cfg.profiles[4].host_ip, g_cfg.profiles[0].host_ip, 4);
            g_cfg.profiles[4].host_port  = BROKER_DEFAULT_PORT;
            g_cfg.profiles[4].print_port = 515u;
            memcpy(g_cfg.profiles[4].devname, "PRT01", 6);
            memcpy(g_cfg.profiles[4].print_queue, "lp", 3);
        }
    }
}

int main(void)
{
    uint8_t phy_addr = 0u;
    uint16_t phy_id1 = 0xFFFFu;
    int phy_found = 0;
    uint32_t post_t0, last_cyc = 0u, last_usb_cyc = 0u;
    int i;

    ptcf_set_defaults(&g_cfg);
    if (spi_flash_load_ptcf(G1_PTCF_FLASH_OFFSET, &g_cfg, g_rx_frame, sizeof(g_rx_frame)) == 0) {
        ensure_multi_profile_defaults();
        uart_puts("PTCF OK\r\n");
    } else {
        ptcf_set_defaults(&g_cfg);
        uart_puts("PTCF DEF\r\n");
    }

    for (i = 0; i < (int)NUM_DISP_SESS; i++) {
        ds5250_init(&g_ds[i],
                    PTCF_PROF_132_GET(&g_cfg, (uint8_t)i) ? DS_MODEL_3477_FC : DS_MODEL_3179_2,
                    (pano5250_cp_t)(g_cfg.codepage % 7u));
    }
    scs_print_init(&g_pr, (pano5250_cp_t)(g_cfg.codepage % 7u),
                   g_cfg.profiles[PR_SESS_IDX].print_mode ? PRINT_MODE_RAW_9100 : PRINT_MODE_LPR_515,
                   g_cfg.profiles[PR_SESS_IDX].print_queue, sock_tx_cb, &g_spool_sock);

    g_ui.dirty = 1u;
    setup_ui_sync_from_ptcf(&g_ui, &g_cfg);
#ifndef HID_NO_MOUSE
    pano5250_mouse_init(&g_mouse);
#endif

    post_t0 = timer_ms();
    render_post_screen();
    delay_ms(55u);

    ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_MII_MODE;
    phy_found = scan_phy(&phy_addr, &phy_id1);
    uart_puts("PHY=");
    uart_hex4(phy_addr);
    uart_puts(" ID1=");
    uart_hex4(phy_id1);
    uart_puts("\r\n");

    reset_network_state();

    {
        int usb_rc = isp_usb_host_init(&g_usb, uart_puts);
        if (usb_rc == 0) {
            g_usb_ok = 1u;
            g_usb_slots = hid_bus_attach_all(&g_hid, &g_usb, 1280u, 960u, g_rx_frame, 1024u, uart_puts);
        }
        uart_puts("USB RC=");
        uart_hex4((uint16_t)usb_rc);
        uart_puts(" SL=");
        uart_hex2(g_usb_slots);
        uart_puts("\r\n");
    }

    g_prev_btn = (uint8_t)(TIMER_GPIO_IN & 1u);
    last_cyc = TIMER_CYCLES_LO;
    last_usb_cyc = last_cyc;
    for (;;) {
        uint32_t now = TIMER_CYCLES_LO;
        uint32_t ms = timer_ms();

        if (g_in_post == 1u && (uint32_t)(ms - post_t0) >= POST_DURATION_MS) {
            g_in_post = 0u;
            repaint_active();
        }

#ifndef HID_NO_MOUSE
        if (g_mouse.visible) {
            uint8_t was = g_mouse.visible;
            pano5250_mouse_tick(&g_mouse, ms, MOUSE_TIMEOUT_MS);
            if (was && !g_mouse.visible) sync_mouse_hw();
        }
#endif

        service_net_and_tn5250(ms);
        poll_uart_kbd();
        if (g_usb_slots > 0u && (now - last_usb_cyc) >= 50000u) {
            last_usb_cyc = now;
            hid_bus_poll(&g_hid, &g_usb, on_usb_hid_event, NULL);
        }

        if ((now - last_cyc) >= 12500000u) { /* ~0.5 s at 25.000 MHz */
            uint8_t btn = (uint8_t)(TIMER_GPIO_IN & 1u);
            last_cyc = now;
            g_beat++;
            TIMER_GPIO_OUT = (TIMER_GPIO_OUT & ~0x07u) | ((g_beat & 1u) ? 0x02u : 0x04u);

            if (btn && !g_prev_btn) {
                if (g_in_setup) exit_setup_mode();
                else enter_setup_mode();
            }
            g_prev_btn = btn;

            if (g_usb_ok && (g_beat & 3u) == 0u && isp_usb_poll_hotplug(&g_usb) > 0) {
                g_usb_slots = hid_bus_attach_all(&g_hid, &g_usb, 1280u, 960u, g_rx_frame, 1024u, uart_puts);
            }

            if (!phy_found) {
                phy_found = scan_phy(&phy_addr, &phy_id1);
            } else if (!g_link_up) {
                uint16_t bmsr = mdio_read(phy_addr, 1u);
                bmsr = mdio_read(phy_addr, 1u);
                if (bmsr & 0x0004u) {
                    uint16_t anar = mdio_read(phy_addr, 4u);
                    uint16_t lpar = mdio_read(phy_addr, 5u);
                    uint16_t common = (uint16_t)(anar & lpar);
                    int si;
                    ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_MII_MODE;
                    g_spd_str = (common & 0x0180u) ? " 100M" : "  10M";
                    g_link_up = 1u;
                    for (si = 0; si < (int)NUM_DISP_SESS; si++) {
                        if (g_cfg.profiles[si].enabled) retry_session(&g_sess[si]);
                    }
                    if (g_cfg.profiles[PR_SESS_IDX].enabled) retry_session(&g_pr_sess);
                    uart_puts("LINK UP");
                    uart_puts(g_spd_str);
                    uart_puts("\r\n");
                }
            } else {
                uint16_t bmsr = mdio_read(phy_addr, 1u);
                bmsr = mdio_read(phy_addr, 1u);
                if ((bmsr & 0x0004u) == 0u) {
                    int si;
                    g_link_up = 0u;
                    g_spd_str = "NO-LK";
                    uart_puts("LINK DOWN\r\n");
                    for (si = 0; si < (int)NUM_DISP_SESS; si++) {
                        if (g_sess[si].stage != ST_IDLE && g_sess[si].stage != ST_LOST) {
                            on_session_drop(&g_sess[si], si, 0u);
                        }
                    }
                    if (g_pr_sess.stage != ST_IDLE && g_pr_sess.stage != ST_LOST) {
                        on_session_drop(&g_pr_sess, (int)PR_SESS_IDX, 0u);
                    }
                } else {
                    step_connection_fsm();
                }
            }

            if (!g_in_setup && !g_in_post) render_oia();
        }
    }
}
