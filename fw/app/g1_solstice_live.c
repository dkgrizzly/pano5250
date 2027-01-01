/* SPDX-License-Identifier: MIT */
/* Pano5250 — Pano Logic G1 Single-Head VGA + 10/100 MII TN5250 + DHCP/Broker */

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
#include "pano5250_tn5250.h"
#include "pano5250_ui.h"
#include "../usb/isp1760_host.h"
#include "../usb/hid_report.h"

#define CELL(attr, ch) ((uint32_t)(((uint32_t)(attr) << 8) | (uint8_t)(ch)))

#define A_GREEN   0x00u
#define A_WHITE   0x01u
#define A_RED     0x02u
#define A_TURQ    0x03u
#define A_YELLOW  0x04u
#define A_PINK    0x05u
#define A_BLUE    0x06u
#define A_RI      0x08u

#define LOCAL_PORT       40525u
#define POST_DURATION_MS 5000u
#define MOUSE_TIMEOUT_MS 3000u
#define DEV_NAME         "CON00"

static ptcf_config_t   g_cfg;
static net_stack_t     g_net;
static dhcp_broker_t   g_dhcp;
static ds5250_t        g_ds;
static tn5250_client_t g_tn;
static setup_ui_t      g_ui;
static isp_usb_bus_t   g_usb;
static hid_bus_mgr_t   g_hid;
#ifndef HID_NO_MOUSE
static pano5250_mouse_t g_mouse;
#endif

static uint8_t         g_in_post        = 1u;
static uint8_t         g_in_setup       = 0u;
static uint8_t         g_prev_btn       = 0u;
static uint8_t         g_usb_ok         = 0u;
static uint8_t         g_usb_slots      = 0u;
static uint8_t         g_net_dirty      = 0u;
static const char     *g_spd_str        = "NO-LK";
static uint32_t        g_beat           = 0u;
static uint8_t         g_rx_frame[1536];
static int             g_sock           = -1;
static uint32_t        g_syn_age        = 0u;
static uint32_t        g_last_gds       = 0u;
static uint32_t        g_frames_rx      = 0u;
static uint32_t        g_frames_tx      = 0u;
static uint32_t        g_crc_errs       = 0u;
static uint8_t         g_prev_crc_stick = 0u;
static uint8_t         g_last_key       = 0u;
static uint8_t         g_caps_lock      = 0u;
static uint8_t         g_esc_state      = 0u; /* 0=idle, 1=ESC, 2=CSI, 3=SS3 */
static uint8_t         g_csi_arg        = 0u;
static uint32_t        g_ms_now         = 0u;
static uint32_t        g_ms_last_cyc    = 0u;
static uint8_t         g_active_host_ip[4] = {10u, 25u, 50u, 111u};
static uint16_t        g_active_host_port = 2323u;
static uint8_t         g_conn_stage     = 0u; /* 0=dhcp/idle, 1=broker_arp, 2=broker_wait, 3=host_arp, 4=tcp */
static uint8_t         g_stage_ticks    = 0u;
static uint8_t         g_arp_target[4];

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

static void put_str(volatile uint32_t *ram, int row, int col, uint8_t attr, const char *s)
{
    int idx = row * 80 + col;
    while (*s != '\0' && col < 80) {
        ram[idx++] = CELL(attr, *s++);
        col++;
    }
}

static void put_centered(volatile uint32_t *ram, int row, uint8_t attr, const char *s)
{
    int len = (int)strlen(s);
    int col = (len < 80) ? (80 - len) / 2 : 0;
    put_str(ram, row, col, attr, s);
}

static void put_dec2(volatile uint32_t *ram, int row, int col, uint8_t attr, uint8_t v)
{
    ram[row * 80 + col]     = CELL(attr, (char)('0' + ((v / 10u) % 10u)));
    ram[row * 80 + col + 1] = CELL(attr, (char)('0' + (v % 10u)));
}

__attribute__((noinline)) static void put_hex(volatile uint32_t *ram, int row, int col, uint8_t attr, uint32_t v, int digits)
{
    static const char hex[] = "0123456789ABCDEF";
    int i;
    for (i = 0; i < digits; i++) {
        ram[row * 80 + col + i] = CELL(attr, hex[(v >> ((digits - 1 - i) * 4)) & 0xFu]);
    }
}

static void put_hex2(volatile uint32_t *ram, int row, int col, uint8_t attr, uint8_t v)  { put_hex(ram, row, col, attr, v, 2); }
static void put_hex4(volatile uint32_t *ram, int row, int col, uint8_t attr, uint16_t v) { put_hex(ram, row, col, attr, v, 4); }
static void put_hex8(volatile uint32_t *ram, int row, int col, uint8_t attr, uint32_t v) { put_hex(ram, row, col, attr, v, 8); }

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

static void udp_rx_cb(void *ctx, const uint8_t src_ip[4],
                      uint16_t src_port, uint16_t dst_port,
                      const uint8_t *data, uint16_t len)
{
    (void)ctx;
    dhcp_broker_udp_rx(&g_dhcp, &g_net, src_ip, src_port, dst_port, data, len);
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

static void sync_mouse_hw(void)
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

static void clear_screen(uint8_t attr)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int i;
    for (i = 0; i < 25 * 80; i++) ram[i] = CELL(attr, ' ');
}

static void render_post_screen(void)
{
    static const char *const logo[8] = {
        "##.######.....######...##.######.....######...",
        "###....###...##....##..###....###...##....##..",
        "###....###.........##..###....###..##......##.",
        "###....###....#######..###....###..##......##.",
        "###....###...##....##..###....###...##....##..",
        "##.######.....######.#.###....###....######...",
        "###...........................................",
        "###..........................................."
    };
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int r, c;

    DISP_CTRL(DISP0_BASE) = DISP_CTRL_OIA_RULE |
                            ((uint32_t)(g_ui.palette & 3u) << DISP_CTRL_PAL_SHIFT) |
                            (g_ui.scanlines ? DISP_CTRL_SCANLINE : 0u);
    DISP_MOUSE(DISP0_BASE) = 0u;
    clear_screen(A_GREEN);

    /* Centered 8-line lowercase "pano" block art on lines 4-11 (rows 3-10) */
    for (r = 0; r < 8; r++) {
        const char *line = logo[r];
        for (c = 0; line[c] != '\0'; c++) {
            if (line[c] == '#') {
                ram[(3 + r) * 80 + 17 + c] = CELL(A_WHITE, 0x93u);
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

static void render_oia(void)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int c;
    uint8_t connected = (uint8_t)(g_sock >= 0 && g_net.sockets[g_sock].state == TCP_ESTABLISHED);

    if (g_ui.debug_oia) {
        static const uint8_t sw_attr[7] = {
            A_GREEN, A_WHITE, A_RED, A_TURQ, A_YELLOW, A_PINK, A_BLUE
        };
        static const char sw_ch[7] = {'G', 'W', 'R', 'T', 'Y', 'P', 'B'};
        int k;
        for (c = 0; c < 80; c++) ram[24 * 80 + c] = CELL(A_WHITE, ' ');
        ram[24 * 80 + 1] = CELL(A_WHITE, connected ? 0xA0u : '?');
        put_str(ram, 24, 3, A_YELLOW | A_RI, "G1");
        put_str(ram, 24, 6, A_GREEN, g_spd_str);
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
        ram[24 * 80 + 48] = CELL(A_TURQ, 'U');
        ram[24 * 80 + 49] = CELL(g_usb_slots ? A_GREEN : A_YELLOW, (uint8_t)('0' + (g_usb_slots & 7u)));
        for (k = 0; k < 7; k++) {
            ram[24 * 80 + 51 + k * 2] = CELL(sw_attr[k] | A_RI, sw_ch[k]);
            ram[24 * 80 + 52 + k * 2] = CELL(A_WHITE, ' ');
        }
        put_str(ram, 24, 66, A_WHITE, "B:");
        put_hex8(ram, 24, 68, A_WHITE, g_beat);
        return;
    }

    /* IBM 3488 InfoWindow II Operator Information Area */
    for (c = 0; c < 80; c++) ram[24 * 80 + c] = CELL(A_WHITE, ' ');
    ram[24 * 80 + 1] = CELL(A_WHITE, connected ? 0xA0u : '?');
    ram[24 * 80 + 3] = CELL(A_WHITE, '1');
    if (!connected) {
        ram[24 * 80 + 6] = CELL(A_WHITE, 0xA1u);
        put_str(ram, 24, 8, A_WHITE, "SYSTEM");
    } else if (g_ds.kbd_locked) {
        ram[24 * 80 + 6] = CELL(A_WHITE, 0xA1u);
        put_str(ram, 24, 8, A_WHITE, "II");
    }
    if (g_ds.insert_mode) {
        ram[24 * 80 + 36] = CELL(A_WHITE, 0xA2u);
    }
    if (g_ds.msg_wait) {
        ram[24 * 80 + 40] = CELL(A_WHITE, 0xA4u);
    }
    put_dec2(ram, 24, 74, A_WHITE, (uint8_t)(g_ds.cur_row + 1u));
    ram[24 * 80 + 76] = CELL(A_WHITE, '/');
    put_dec2(ram, 24, 77, A_WHITE, (uint8_t)(g_ds.cur_col + 1u));
}

static void flush_5250_screen(void)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    uint16_t i;
    uint16_t total = (uint16_t)(g_ds.rows * g_ds.cols);
    if (total > 24u * 80u) total = 24u * 80u;
    for (i = 0u; i < total; i++) {
        uint8_t g = pano5250_ebcdic_to_glyph(g_ds.codepage, g_ds.ebcdic[i]);
        ram[i] = ((uint32_t)g_ds.attr[i] << 8) | g;
    }
    DISP_CURSOR(DISP0_BASE) = ((uint32_t)g_ds.cur_col << 8) | (uint32_t)g_ds.cur_row;
    render_oia();
}

static void apply_ui_settings(void)
{
    uint32_t ctrl = DISP_CTRL_OIA_RULE |
                    ((!g_in_setup && !g_in_post) ? DISP_CTRL_CURSOR_EN : 0u) |
                    ((uint32_t)(g_ui.palette & 3u) << DISP_CTRL_PAL_SHIFT) |
                    (g_ui.scanlines ? DISP_CTRL_SCANLINE : 0u) |
                    (g_ui.cursor_blk ? DISP_CTRL_CURSOR_BLK : 0u);
    DISP_CTRL(DISP0_BASE) = ctrl;
    g_ds.codepage = (pano5250_cp_t)(g_ui.codepage_idx % 7u);
    sync_mouse_hw();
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

static void enter_setup_mode(void)
{
    g_in_post  = 0u;
    g_in_setup = 1u;
    g_ui.exit_req = 0u;
    g_ui.status_kind = 0u;
    g_ui.dirty = 1u;
    render_setup_screen();
    uart_puts("[SETUP ON]\r\n");
}

static void exit_setup_mode(void)
{
    g_in_setup = 0u;
    g_ui.edit_active = 0u;
    g_ui.exit_req = 0u;
    if ((g_ui.dhcp != (g_cfg.use_dhcp != 0u)) ||
        memcmp(g_ui.static_ip, g_cfg.static_ip, 4) != 0 ||
        memcmp(g_ui.netmask,   g_cfg.netmask,   4) != 0 ||
        memcmp(g_ui.gateway,   g_cfg.gateway,   4) != 0 ||
        memcmp(g_ui.dns_ip,    g_cfg.dns_ip,    4) != 0 ||
        memcmp(g_ui.host_ip,   g_cfg.profiles[0].host_ip, 4) != 0 ||
        g_ui.host_port != g_cfg.profiles[0].host_port) {
        setup_ui_sync_to_ptcf(&g_ui, &g_cfg);
        g_net_dirty = 1u;
    }
    apply_ui_settings();
    if (g_tn.records_rx > 0u) {
        flush_5250_screen();
    } else {
        clear_screen(A_GREEN);
        render_oia();
    }
    uart_puts("[SETUP OFF]\r\n");
}

static void save_setup_to_flash(void)
{
    int rc;
    setup_ui_sync_to_ptcf(&g_ui, &g_cfg);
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
    g_net_dirty = 1u;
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

static void dispatch_key_event(pano5250_key_event_t ev)
{
    int mdt_len;
    if (ev.kind == KEY_ACT_NONE) return;
#ifndef HID_NO_MOUSE
    if (g_mouse.visible) {
        pano5250_mouse_hide(&g_mouse);
        sync_mouse_hw();
    }
#endif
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
        else if (ev.kind == KEY_ACT_AID && ev.value == (uint8_t)(AID_PF1 + 2u)) sk = SETUP_KEY_F3_EXIT;
        else if (ev.kind == KEY_ACT_AID && ev.value == (uint8_t)(AID_PF1 + 9u)) sk = SETUP_KEY_F10_SAVE;
        else if (ev.kind == KEY_ACT_CHAR) {
            if (ev.value == ' ') {
                sk = SETUP_KEY_ENTER;
            } else if (ev.value == 'q' || ev.value == 'Q') {
                sk = SETUP_KEY_ESC;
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
    mdt_len = ds5250_handle_key(&g_ds, ev, g_rx_frame, 450u);
    if (g_tn.records_rx > 0u) {
        flush_5250_screen();
    }
    if (mdt_len > 0 && g_sock >= 0 && g_net.sockets[g_sock].state == TCP_ESTABLISHED) {
        (void)tn5250_send_gds(&g_tn, 0x03u, g_rx_frame, (uint16_t)mdt_len);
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
    if (ev->type == HID_EVT_KEY && ev->down && (!ev->is_mod || ev->usage == 0xE4u)) {
        uint8_t mods = ev->mods;
        pano5250_key_event_t kev;
        if (ev->usage == 0x39u) {
            g_caps_lock ^= 1u;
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
#ifndef HID_NO_MOUSE
    else if (ev->type == HID_EVT_MOUSE && !g_in_post && !g_in_setup) {
        if (ev->is_abs) {
            pano5250_mouse_set_abs(&g_mouse, (uint16_t)ev->dx, (uint16_t)ev->dy,
                                   ev->buttons, 0u, g_ui.mode_132);
        } else {
            pano5250_mouse_update(&g_mouse, (int8_t)ev->dx, (int8_t)ev->dy,
                                  ev->buttons, 0u, g_ui.mode_132);
        }
        pano5250_mouse_show(&g_mouse, timer_ms());
        sync_mouse_hw();
        if (g_mouse.left_click) {
            int mdt_len = ds5250_handle_mouse_click(&g_ds, g_mouse.row, g_mouse.col,
                                                    g_rx_frame, 256u);
            if (g_tn.records_rx > 0u) flush_5250_screen();
            if (mdt_len > 0 && g_sock >= 0 && g_net.sockets[g_sock].state == TCP_ESTABLISHED) {
                (void)tn5250_send_gds(&g_tn, 0x03u, g_rx_frame, (uint16_t)mdt_len);
            }
        }
    }
#endif
}

static void service_net_and_tn5250(void)
{
    poll_eth_rx();
    if (g_sock >= 0 && g_net.sockets[g_sock].state == TCP_ESTABLISHED) {
        int n = net_tcp_recv(&g_net, g_sock, g_rx_frame, (uint16_t)sizeof(g_rx_frame));
        if (n > 0) {
            tn5250_rx(&g_tn, g_rx_frame, (uint16_t)n);
            if (g_tn.records_rx != g_last_gds) {
                g_last_gds = g_tn.records_rx;
                if (!g_in_setup && !g_in_post) flush_5250_screen();
                uart_puts("[GDS ");
                uart_hex4((uint16_t)g_tn.records_rx);
                uart_puts("]\r\n");
            }
        }
    }
}

static void reset_network_state(void)
{
    if (g_sock >= 0) {
        (void)net_tcp_close(&g_net, g_sock);
        g_sock = -1;
    }
    g_net.peer_valid = 0u;
    g_syn_age = 0u;
    g_last_gds = 0u;
    g_stage_ticks = 0u;
    g_net_dirty = 0u;

    if (g_cfg.use_dhcp) {
        static const uint8_t zero_ip[4] = {0u, 0u, 0u, 0u};
        net_init(&g_net, g_cfg.mac_addr, zero_ip, eth_tx_cb, NULL);
        g_net.udp_cb = udp_rx_cb;
        dhcp_broker_init(&g_dhcp, 0x52500001u ^ TIMER_CYCLES_LO);
        g_conn_stage = 0u;
    } else {
        net_init(&g_net, g_cfg.mac_addr, g_cfg.static_ip, eth_tx_cb, NULL);
        memcpy(g_net.netmask, g_cfg.netmask, 4);
        memcpy(g_net.gateway, g_cfg.gateway, 4);
        memcpy(g_net.dns_ip,  g_cfg.dns_ip,  4);
        g_net.udp_cb = udp_rx_cb;
        memset(&g_dhcp, 0, sizeof(g_dhcp));
        if (g_cfg.profiles[0].host_port == BROKER_DEFAULT_PORT) {
            memcpy(g_dhcp.broker_ip, g_cfg.profiles[0].host_ip, 4);
            g_dhcp.broker_port = BROKER_DEFAULT_PORT;
            g_dhcp.broker_state = BROKER_ST_IDLE;
            g_dhcp.broker_retries = 0u;
            net_next_hop(&g_net, g_dhcp.broker_ip, g_arp_target);
            g_conn_stage = 1u;
        } else {
            memcpy(g_active_host_ip, g_cfg.profiles[0].host_ip, 4);
            g_active_host_port = g_cfg.profiles[0].host_port;
            net_next_hop(&g_net, g_active_host_ip, g_arp_target);
            g_conn_stage = 3u;
        }
    }
}

static void step_connection_fsm(void)
{
    if (g_net_dirty) {
        reset_network_state();
    }

    if (g_conn_stage == 0u) {
        if (g_dhcp.state == DHCP_ST_BOUND) {
            uart_puts("DHCP OK\r\n");
            if (g_dhcp.opt224_valid) {
                uart_puts("OPT224 OK\r\n");
                g_net.peer_valid = 0u;
                net_next_hop(&g_net, g_dhcp.broker_ip, g_arp_target);
                g_stage_ticks = 0u;
                g_conn_stage = 1u;
            } else if (g_cfg.profiles[0].host_port == BROKER_DEFAULT_PORT) {
                memcpy(g_dhcp.broker_ip, g_cfg.profiles[0].host_ip, 4);
                g_dhcp.broker_port = BROKER_DEFAULT_PORT;
                g_dhcp.broker_state = BROKER_ST_IDLE;
                g_dhcp.broker_retries = 0u;
                g_net.peer_valid = 0u;
                net_next_hop(&g_net, g_dhcp.broker_ip, g_arp_target);
                g_stage_ticks = 0u;
                g_conn_stage = 1u;
            } else {
                memcpy(g_active_host_ip, g_cfg.profiles[0].host_ip, 4);
                g_active_host_port = g_cfg.profiles[0].host_port;
                g_net.peer_valid = 0u;
                net_next_hop(&g_net, g_active_host_ip, g_arp_target);
                g_stage_ticks = 0u;
                g_conn_stage = 3u;
            }
        } else if ((g_stage_ticks & 3u) == 0u) {
            if (g_dhcp.retries >= 8u) {
                uart_puts("DHCP FALLBACK\r\n");
                memcpy(g_net.local_ip, g_cfg.static_ip, 4);
                memcpy(g_net.netmask,  g_cfg.netmask,   4);
                memcpy(g_net.gateway,  g_cfg.gateway,   4);
                memcpy(g_net.dns_ip,   g_cfg.dns_ip,    4);
                memcpy(g_active_host_ip, g_cfg.profiles[0].host_ip, 4);
                g_active_host_port = g_cfg.profiles[0].host_port;
                g_net.peer_valid = 0u;
                net_next_hop(&g_net, g_active_host_ip, g_arp_target);
                g_stage_ticks = 0u;
                g_conn_stage = 3u;
            } else {
                (void)dhcp_tx_discover(&g_dhcp, &g_net);
            }
        }
        g_stage_ticks++;
        return;
    }

    if (g_conn_stage == 1u) {
        if (!g_net.peer_valid) {
            (void)net_tx_arp_request(&g_net, g_arp_target);
            if (++g_stage_ticks >= 10u) {
                memcpy(g_active_host_ip, g_cfg.profiles[0].host_ip, 4);
                g_active_host_port = g_cfg.profiles[0].host_port;
                g_net.peer_valid = 0u;
                net_next_hop(&g_net, g_active_host_ip, g_arp_target);
                g_conn_stage = 3u;
            }
        } else {
            g_stage_ticks = 0u;
            (void)broker_tx_alloc(&g_dhcp, &g_net, g_net.peer_mac, 0u);
            g_conn_stage = 2u;
        }
        return;
    }

    if (g_conn_stage == 2u) {
        if (g_dhcp.broker_state == BROKER_ST_OK) {
            uart_puts("BROKER OK\r\n");
            memcpy(g_active_host_ip, g_dhcp.broker_ip, 4);
            g_active_host_port = g_dhcp.alloc_port;
            g_conn_stage = 4u;
            g_stage_ticks = 0u;
        } else if (g_dhcp.broker_state == BROKER_ST_FAIL || g_dhcp.broker_retries >= 4u) {
            uart_puts("BROKER FALLBACK\r\n");
            memcpy(g_active_host_ip, g_cfg.profiles[0].host_ip, 4);
            g_active_host_port = (g_cfg.profiles[0].host_port == BROKER_DEFAULT_PORT)
                                 ? 23u : g_cfg.profiles[0].host_port;
            g_net.peer_valid = 0u;
            net_next_hop(&g_net, g_active_host_ip, g_arp_target);
            g_conn_stage = 3u;
        } else if ((++g_stage_ticks & 3u) == 0u) {
            (void)broker_tx_alloc(&g_dhcp, &g_net, g_net.peer_mac, 0u);
        }
        return;
    }

    if (g_conn_stage == 3u) {
        if (!g_net.peer_valid) {
            (void)net_tx_arp_request(&g_net, g_arp_target);
        } else {
            uart_puts("ARP OK\r\n");
            g_conn_stage = 4u;
        }
        return;
    }

    /* Stage 4: Maintain TN5250 TCP connection */
    if (g_sock < 0 || g_net.sockets[g_sock].state == TCP_CLOSED) {
        g_syn_age = 0u;
        g_last_gds = 0u;
        tn5250_init(&g_tn, &g_ds, NULL, DEV_NAME, "IBM-3179-2",
                    pano5250_cp_ccsid((pano5250_cp_t)g_ds.codepage),
                    tn_tx_cb, &g_sock);
        g_sock = net_tcp_connect(&g_net, g_active_host_ip, g_net.peer_mac,
                                 (uint16_t)(LOCAL_PORT + (g_beat & 0xFFu)),
                                 g_active_host_port);
    } else if (g_net.sockets[g_sock].state == TCP_SYN_SENT) {
        if (++g_syn_age >= 6u) {
            g_net.sockets[g_sock].state = TCP_CLOSED;
            g_syn_age = 0u;
        }
    } else {
        g_syn_age = 0u;
    }
}

int main(void)
{
    uint8_t phy_addr = 0u;
    uint16_t phy_id1 = 0xFFFFu;
    int phy_found = 0;
    uint8_t link_up = 0u;
    uint32_t post_t0, last_cyc = 0u, last_usb_cyc = 0u;

    UART_DIV = 217u;
    g_ms_last_cyc = TIMER_CYCLES_LO;

    ptcf_set_defaults(&g_cfg);
    if (spi_flash_load_ptcf(G1_PTCF_FLASH_OFFSET, &g_cfg, g_rx_frame, sizeof(g_rx_frame)) == 0) {
        uart_puts("PTCF OK\r\n");
    } else {
        ptcf_set_defaults(&g_cfg);
        uart_puts("PTCF DEF\r\n");
    }

    ds5250_init(&g_ds, DS_MODEL_3179_2, (pano5250_cp_t)(g_cfg.codepage % 7u));
    setup_ui_init(&g_ui);
    setup_ui_sync_from_ptcf(&g_ui, &g_cfg);
#ifndef HID_NO_MOUSE
    pano5250_mouse_init(&g_mouse);
#endif

    post_t0 = timer_ms();
    render_post_screen();
    uart_puts("\r\nG1\r\n");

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

        if (g_in_post && (uint32_t)(ms - post_t0) >= POST_DURATION_MS) {
            g_in_post = 0u;
            apply_ui_settings();
            if (g_tn.records_rx > 0u) {
                flush_5250_screen();
            } else {
                clear_screen(A_GREEN);
                render_oia();
            }
        }

#ifndef HID_NO_MOUSE
        if (g_mouse.visible) {
            uint8_t was = g_mouse.visible;
            pano5250_mouse_tick(&g_mouse, ms, MOUSE_TIMEOUT_MS);
            if (was && !g_mouse.visible) sync_mouse_hw();
        }
#endif

        service_net_and_tn5250();
        poll_uart_kbd();
        if (g_usb_slots > 0u && (now - last_usb_cyc) >= 200000u) {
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

            if (g_usb_ok && isp_usb_poll_hotplug(&g_usb) > 0) {
                g_usb_slots = hid_bus_attach_all(&g_hid, &g_usb, 1280u, 960u, g_rx_frame, 1024u, uart_puts);
            }

            if (!phy_found) {
                phy_found = scan_phy(&phy_addr, &phy_id1);
            } else if (!link_up) {
                uint16_t bmsr = mdio_read(phy_addr, 1u);
                bmsr = mdio_read(phy_addr, 1u);
                if (bmsr & 0x0004u) {
                    uint16_t anar = mdio_read(phy_addr, 4u);
                    uint16_t lpar = mdio_read(phy_addr, 5u);
                    uint16_t common = (uint16_t)(anar & lpar);
                    ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_MII_MODE;
                    g_spd_str = (common & 0x0180u) ? " 100M" : "  10M";
                    link_up = 1u;
                    uart_puts("LINK UP");
                    uart_puts(g_spd_str);
                    uart_puts("\r\n");
                }
            } else {
                step_connection_fsm();
            }

            if (!g_in_setup && !g_in_post) render_oia();
        }
    }
}
