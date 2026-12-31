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

static const uint8_t  MY_MAC[6]   = {0x02u, 0x52u, 0x50u, 0x00u, 0x50u, 0xF6u};
static const uint8_t  MY_IP[4]    = {10u, 25u, 50u, 246u};
static const uint8_t  HOST_IP[4]  = {10u, 25u, 48u, 233u};
static const uint16_t HOST_PORT   = 2333u;
static const uint16_t LOCAL_PORT  = 40525u;
static const char    *DEV_NAME    = "CON00";

static net_stack_t     g_net;
static ds5250_t        g_ds;
static tn5250_client_t g_tn;
static setup_ui_t      g_ui;
static isp_usb_bus_t   g_usb;
static hid_bus_mgr_t   g_hid;
static uint8_t         g_in_setup       = 1u;
static uint8_t         g_prev_btn       = 0u;
static uint8_t         g_usb_ok         = 0u;
static uint8_t         g_usb_slots      = 0u;
static const char     *g_spd_str        = "NO-LK";
static uint32_t        g_beat           = 0u;
static uint8_t         g_rx_frame[1536];
static uint8_t         g_tcp_rx[512];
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
    uint16_t i;
    uint16_t total = (uint16_t)(g_ds.rows * g_ds.cols);
    if (total > 24u * 80u) total = 24u * 80u;
    for (i = 0u; i < total; i++) {
        uint8_t g = pano5250_ebcdic_to_glyph(g_ds.codepage, g_ds.ebcdic[i]);
        ram[i] = ((uint32_t)g_ds.attr[i] << 8) | g;
    }
    DISP_CURSOR(DISP0_BASE) = ((uint32_t)g_ds.cur_col << 8) | (uint32_t)g_ds.cur_row;
}

static void render_oia(const char *spd_str, uint32_t beat);
static void init_banner(void);

static void apply_ui_settings(void)
{
    uint32_t ctrl = DISP_CTRL_OIA_RULE |
                    (!g_in_setup ? DISP_CTRL_CURSOR_EN : 0u) |
                    ((uint32_t)(g_ui.palette & 3u) << DISP_CTRL_PAL_SHIFT) |
                    (g_ui.scanlines ? DISP_CTRL_SCANLINE : 0u) |
                    (g_ui.cursor_blk ? DISP_CTRL_CURSOR_BLK : 0u);
    DISP_CTRL(DISP0_BASE) = ctrl;
    g_ds.codepage = (pano5250_cp_t)(g_ui.codepage_idx % 7u);
}

static void render_setup_screen(void)
{
    apply_ui_settings();
    setup_ui_render_mmio(&g_ui, DISP_CELL_RAM(DISP0_BASE));
    if (g_ui.save_req) {
        g_ui.save_req = 0u;
        put_str(DISP_CELL_RAM(DISP0_BASE), 24, 10, A_YELLOW, "APPLIED   ");
        uart_puts("[SETUP SAVE]\r\n");
    }
    g_ui.dirty = 0u;
}

static void enter_setup_mode(void)
{
    g_in_setup = 1u;
    g_ui.exit_req = 0u;
    g_ui.dirty = 1u;
    render_setup_screen();
    uart_puts("[SETUP ON]\r\n");
}

static void exit_setup_mode(void)
{
    g_in_setup = 0u;
    g_ui.exit_req = 0u;
    apply_ui_settings();
    if (g_tn.records_rx > 0u) {
        flush_5250_screen();
    } else {
        init_banner();
    }
    render_oia(g_spd_str, g_beat);
    uart_puts("[SETUP OFF]\r\n");
}

static void handle_setup_key(setup_key_t sk)
{
    setup_ui_handle_key(&g_ui, sk);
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
    if (ev.kind == KEY_ACT_SETUP) {
        if (g_in_setup) exit_setup_mode();
        else enter_setup_mode();
        return;
    }
    if (g_in_setup) {
        setup_key_t sk = SETUP_KEY_NONE;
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
            if (!g_in_setup) uart_putc((char)b);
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
    if (ev->type == HID_EVT_KEY && ev->down && !ev->is_mod) {
        pano5250_key_event_t kev = pano5250_hid_translate(g_ui.kbd_122, ev->mods, ev->usage);
        g_last_key = ev->usage;
        uart_puts("[USB KEY u=");
        uart_hex2(ev->usage);
        uart_puts(" m=");
        uart_hex2(ev->mods);
        uart_puts("]\r\n");
        if (kev.kind != KEY_ACT_NONE) {
            dispatch_key_event(kev);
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
                if (!g_in_setup) flush_5250_screen();
                uart_puts("[GDS ");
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
    ram[24 * 80 + 48] = CELL(A_TURQ, 'U');
    ram[24 * 80 + 49] = CELL(g_usb_slots ? A_GREEN : A_YELLOW, (uint8_t)('0' + (g_usb_slots & 7u)));

    for (k = 0; k < 7; k++) {
        ram[24 * 80 + 51 + k * 2] = CELL(sw_attr[k] | A_RI, sw_ch[k]);
        ram[24 * 80 + 52 + k * 2] = CELL(A_WHITE, ' ');
    }
    put_str(ram, 24, 66, A_WHITE, "B:");
    put_hex8(ram, 24, 68, A_WHITE, beat);
}

static void show_phy_line(uint8_t phy_addr, uint16_t phy_id1)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    put_str(ram, 7, 12, A_YELLOW, "PHY=");
    put_hex2(ram, 7, 16, A_YELLOW, phy_addr);
    put_str(ram, 7, 20, A_YELLOW, "ID1=");
    put_hex4(ram, 7, 24, A_YELLOW, phy_id1);
}

static void init_banner(void)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP0_BASE);
    int i;
    DISP_CTRL(DISP0_BASE)   = DISP_CTRL_OIA_RULE | DISP_CTRL_CURSOR_EN;
    DISP_CURSOR(DISP0_BASE) = 0u;
    for (i = 0; i < 25 * 80; i++) ram[i] = CELL(A_GREEN, ' ');

    put_str(ram, 2, 6, A_WHITE | A_RI, " PANO5250 G1 ");
    put_str(ram, 4, 6, A_TURQ,  "10.25.50.246");
    put_str(ram, 5, 6, A_TURQ,  "10.25.48.233:2333");
}

int main(void)
{
    uint8_t phy_addr = 0u;
    uint16_t phy_id1 = 0xFFFFu;
    int phy_found = 0;
    uint8_t link_up = 0u;
    uint8_t arp_logged = 0u;
    uint8_t tcp_logged = 0u;
    uint32_t last_cyc = 0u, last_usb_cyc = 0u;

    UART_DIV = 217u;
    g_ms_last_cyc = TIMER_CYCLES_LO;

    ds5250_init(&g_ds, DS_MODEL_3179_2, CP_037);
    setup_ui_init(&g_ui);
    enter_setup_mode();
    uart_puts("\r\nG1\r\n");

    /* Wait for ~42 ms KSZ8721BL hardware reset release plus strap settle */
    delay_ms(55u);

    ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_MII_MODE;
    phy_found = scan_phy(&phy_addr, &phy_id1);
    if (!g_in_setup) show_phy_line(phy_addr, phy_id1);
    uart_puts("PHY=");
    uart_hex4(phy_addr);
    uart_puts(" ID1=");
    uart_hex4(phy_id1);
    uart_puts("\r\n");

    net_init(&g_net, MY_MAC, MY_IP, eth_tx_cb, NULL);
    tn5250_init(&g_tn, &g_ds, NULL, DEV_NAME, "IBM-3179-2", 37u,
                tn_tx_cb, &g_sock);

    {
        int usb_rc = isp_usb_host_init(&g_usb, uart_puts);
        if (usb_rc == 0) {
            g_usb_ok = 1u;
            g_usb_slots = hid_bus_attach_all(&g_hid, &g_usb, 1280u, 1024u, g_rx_frame, 512u, uart_puts);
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
                g_usb_slots = hid_bus_attach_all(&g_hid, &g_usb, 1280u, 1024u, g_rx_frame, 512u, uart_puts);
                uart_puts("RE=");
                uart_hex2(g_usb_slots);
                uart_puts("\r\n");
            }

            if (!phy_found) {
                phy_found = scan_phy(&phy_addr, &phy_id1);
                if (phy_found && !g_in_setup) show_phy_line(phy_addr, phy_id1);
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
            } else if (!g_net.peer_valid) {
                (void)net_tx_arp_request(&g_net, HOST_IP);
            } else {
                if (!arp_logged) {
                    arp_logged = 1u;
                    uart_puts("ARP OK\r\n");
                }
                if (g_sock < 0 || g_net.sockets[g_sock].state == TCP_CLOSED) {
                    g_syn_age = 0u;
                    g_last_gds = 0u;
                    tcp_logged = 0u;
                    tn5250_init(&g_tn, &g_ds, NULL, DEV_NAME, "IBM-3179-2", 37u,
                                tn_tx_cb, &g_sock);
                    g_sock = net_tcp_connect(&g_net, HOST_IP, g_net.peer_mac,
                                             (uint16_t)(LOCAL_PORT + (g_beat & 0xFFu)),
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
                        uart_puts("TCP OK\r\n");
                    }
                }
            }

            if ((g_beat & 3u) == 0u) {
                uint32_t gpio_in = TIMER_GPIO_IN;
                uart_puts("HB=");
                uart_hex4((uint16_t)g_beat);
                uart_puts(" ");
                uart_puts(g_spd_str);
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
                uart_puts(" D3=");
                uart_hex(g_usb.last_dw3, 8);
                uart_puts("\r\n");
            }

            if (!g_in_setup) render_oia(g_spd_str, g_beat);
        }
    }
}
