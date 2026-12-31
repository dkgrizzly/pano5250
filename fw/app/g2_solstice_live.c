/* SPDX-License-Identifier: MIT */
/* Pano5250 — G2 Rev B Dual-Head (DVI0 + DVI1) live S/38 TN5250 + USB3300/HID */

#include <stddef.h>
#include <stdint.h>
#include "pano5250_hw.h"
#include "pano5250_mem.h"
#include "pano5250_net.h"
#include "pano5250_ebcdic.h"
#include "pano5250_hid.h"
#include "pano5250_usb_host.h"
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

static net_stack_t      g_net;
static ds5250_t         g_ds[2];
static tn5250_client_t  g_tn[2];
static usb_host_t       g_usb;
static pano5250_mouse_t g_mouse;
static uint16_t         g_cells[25 * 80];
static uint8_t          g_rx_frame[1536];
static uint8_t          g_tcp_rx[1024];
static uint8_t          g_mdt_buf[512];
static int              g_sock[2]        = {-1, -1};
static uint32_t         g_syn_age[2]     = {0u, 0u};
static uint32_t         g_last_gds[2]    = {0u, 0u};
static uint8_t          g_active_head    = 0u;
static uint32_t         g_frames_rx      = 0u;
static uint32_t         g_frames_tx      = 0u;
static uint32_t         g_crc_errs       = 0u;
static uint8_t          g_prev_crc_stick = 0u;
static uint32_t         g_ms_now         = 0u;
static uint32_t         g_ms_last_cyc    = 0u;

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

static uint32_t timer_ms(void)
{
    uint32_t now = TIMER_CYCLES_LO;
    uint32_t diff = now - g_ms_last_cyc;
    if (diff >= 50000u) {
        uint32_t dm = diff / 50000u;
        g_ms_now += dm;
        g_ms_last_cyc += dm * 50000u;
    }
    return g_ms_now;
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
        ETH_RX_LEN = 0u; /* release RX BRAM */
        g_frames_rx++;
        net_rx_frame(&g_net, g_rx_frame, rlen);
    }
}

/* USB3300 ULPI HAL callbacks with 10 ms bounded timeouts */
static uint8_t uhal_reg_rd(void *ctx, uint8_t reg)
{
    uint32_t t0 = timer_ms();
    (void)ctx;
    while ((USB_STATUS & (USB_ST_XFER_BUSY | USB_ST_REG_BUSY)) && (timer_ms() - t0) < 10u) {
    }
    if (USB_STATUS & (USB_ST_XFER_BUSY | USB_ST_REG_BUSY)) return 0xFFu;
    USB_REG_CMD = (1u << 31) | ((uint32_t)(reg & 0x3Fu) << 16);
    t0 = timer_ms();
    while ((USB_STATUS & USB_ST_REG_BUSY) && (timer_ms() - t0) < 10u) {
    }
    if (USB_STATUS & USB_ST_REG_BUSY) return 0xFFu;
    return (uint8_t)(USB_REG_CMD & 0xFFu);
}

static void uhal_reg_wr(void *ctx, uint8_t reg, uint8_t val)
{
    uint32_t t0 = timer_ms();
    (void)ctx;
    while ((USB_STATUS & (USB_ST_XFER_BUSY | USB_ST_REG_BUSY)) && (timer_ms() - t0) < 10u) {
    }
    if (USB_STATUS & (USB_ST_XFER_BUSY | USB_ST_REG_BUSY)) return;
    USB_REG_CMD = (1u << 31) | (1u << 24) | ((uint32_t)(reg & 0x3Fu) << 16) | (uint32_t)val;
    t0 = timer_ms();
    while ((USB_STATUS & USB_ST_REG_BUSY) && (timer_ms() - t0) < 10u) {
    }
}

static uint8_t uhal_xfer(void *ctx, uint8_t ls, uint8_t tok, uint8_t dpid,
                         uint8_t addr, uint8_t ep, const uint8_t *tx, uint8_t tx_len,
                         uint8_t *rx, uint8_t *rx_len)
{
    uint32_t i, st, t0;
    (void)ctx;
    if (rx_len) *rx_len = 0u;
    t0 = timer_ms();
    while ((USB_STATUS & (USB_ST_XFER_BUSY | USB_ST_REG_BUSY)) && (timer_ms() - t0) < 10u) {
    }
    if (USB_STATUS & (USB_ST_XFER_BUSY | USB_ST_REG_BUSY)) return USB_RES_ERR;
    USB_CTRL = (USB_CTRL & ~USB_CTRL_TX_CLEAR) | USB_CTRL_TX_CLEAR;
    if (tx && tx_len > 0u) {
        for (i = 0u; i < tx_len; i++) USB_TX_DATA = (uint32_t)tx[i];
    }
    USB_XFER_CMD = (1u << 31) |
                   ((uint32_t)(ls & 1u) << 28) |
                   ((uint32_t)(tok & 0xFu) << 24) |
                   ((uint32_t)(dpid & 0xFu) << 20) |
                   ((uint32_t)(ep & 0xFu) << 16) |
                   ((uint32_t)(addr & 0x7Fu) << 8) |
                   (uint32_t)(tx_len & 0x7Fu);
    t0 = timer_ms();
    do {
        st = USB_STATUS;
    } while ((st & USB_ST_XFER_BUSY) && (timer_ms() - t0) < 10u);
    if (st & USB_ST_XFER_BUSY) return USB_RES_ERR;

    if (tok == USB_PID_IN && ((st & USB_ST_RES_MASK) >> USB_ST_RES_SHIFT) == USB_RES_ACK) {
        uint8_t n = (uint8_t)(USB_RX_LEN & 0x7Fu);
        if (n > 64u) n = 64u;
        for (i = 0u; i < n; i++) {
            uint8_t b = (uint8_t)(USB_RX_DATA & 0xFFu);
            if (rx) rx[i] = b;
        }
        if (rx_len) *rx_len = n;
    }
    return (uint8_t)((st & USB_ST_RES_MASK) >> USB_ST_RES_SHIFT);
}

static void service_net_and_tn5250(void);

static void uhal_delay_ms(void *ctx, uint32_t ms)
{
    uint32_t start = timer_ms();
    (void)ctx;
    while ((timer_ms() - start) < ms) {
        service_net_and_tn5250();
    }
}

static void uhal_set_ctrl(void *ctx, uint32_t ctrl) { (void)ctx; USB_CTRL = ctrl; }
static uint32_t uhal_get_status(void *ctx) { (void)ctx; return USB_STATUS; }
static uint32_t uhal_get_dbg(void *ctx) { (void)ctx; return USB_DBG; }
static void uhal_set_ipg(void *ctx, uint16_t ipg) { (void)ctx; USB_IPG = (uint32_t)ipg; }
static uint32_t uhal_get_trace(void *ctx) { (void)ctx; return USB_TRACE; }
static uint32_t uhal_get_diag2(void *ctx) { (void)ctx; return USB_DIAG2; }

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

static void service_net_and_tn5250(void)
{
    int h;
    poll_eth_rx();
    for (h = 0; h < 2; h++) {
        if (g_sock[h] >= 0 && g_net.sockets[g_sock[h]].state == TCP_ESTABLISHED) {
            int n = net_tcp_recv(&g_net, g_sock[h], g_tcp_rx, sizeof(g_tcp_rx));
            if (n > 0) {
                tn5250_rx(&g_tn[h], g_tcp_rx, (uint16_t)n);
                if (g_tn[h].records_rx != g_last_gds[h]) {
                    g_last_gds[h] = g_tn[h].records_rx;
                    flush_5250_screen(h);
                }
            }
        }
    }
}

static void on_usb_key(void *ctx, uint8_t mods, uint8_t usage)
{
    pano5250_key_event_t ev = pano5250_hid_translate(0u, mods, usage);
    int h = (int)g_active_head;
    int mdt_len;
    (void)ctx;

    if (ev.kind == KEY_ACT_SESS_JUMP) {
        if (ev.value < 2u) g_active_head = ev.value;
        return;
    }
    if (ev.kind == KEY_ACT_NONE) return;

    mdt_len = ds5250_handle_key(&g_ds[h], ev, g_mdt_buf, sizeof(g_mdt_buf));
    flush_5250_screen(h);
    if (mdt_len > 0 && g_sock[h] >= 0 && g_net.sockets[g_sock[h]].state == TCP_ESTABLISHED) {
        (void)tn5250_send_gds(&g_tn[h], 0x03u, g_mdt_buf, (uint16_t)mdt_len);
    }
}

static void on_usb_mouse(void *ctx, int8_t dx, int8_t dy, uint8_t buttons)
{
    int h = (int)g_active_head;
    (void)ctx;
    pano5250_mouse_update(&g_mouse, dx, dy, buttons, 0u, g_ds[h].mode_132);
    if (g_mouse.left_click) {
        int mdt_len = ds5250_handle_mouse_click(&g_ds[h], g_mouse.row, g_mouse.col,
                                                g_mdt_buf, sizeof(g_mdt_buf));
        flush_5250_screen(h);
        if (mdt_len > 0 && g_sock[h] >= 0 && g_net.sockets[g_sock[h]].state == TCP_ESTABLISHED) {
            (void)tn5250_send_gds(&g_tn[h], 0x03u, g_mdt_buf, (uint16_t)mdt_len);
        }
    }
}

static const char *usb_status_str(void)
{
    if (!g_usb.phy_ok) return "--";
    if (g_usb.kbd_count > 0u && g_usb.mouse_count > 0u) return "KM";
    if (g_usb.kbd_count > 0u) return "KB";
    if (g_usb.mouse_count > 0u) return "MS";
    if (g_usb.hub_ok) return "HB";
    return "PH";
}

static void render_oia_head(int h, const char *spd_str, uint32_t beat)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP_BASE[h]);
    int c;
    for (c = 0; c < 80; c++) ram[24 * 80 + c] = CELL(A_WHITE, ' ');
    ram[24 * 80 + 1] = CELL(A_WHITE, 0xA0u);
    put_str(ram, 24, 3, (g_active_head == (uint8_t)h) ? (A_YELLOW | A_RI) : A_TURQ,
            h == 0 ? "H0" : "H1");
    put_str(ram, 24, 6,  A_GREEN, spd_str);

    if (h == 0) {
        put_str(ram, 24, 12, A_YELLOW, "RX:");
        put_hex8(ram, 24, 15, A_YELLOW, g_frames_rx);
        put_str(ram, 24, 24, A_YELLOW, "TX:");
        put_hex8(ram, 24, 27, A_YELLOW, g_frames_tx);
        put_str(ram, 24, 36, A_TURQ, "GDS:");
        put_hex4(ram, 24, 40, A_TURQ, (uint16_t)g_tn[0].records_rx);
        put_str(ram, 24, 45, A_GREEN, "USB:");
        put_str(ram, 24, 49, g_usb.kbd_count ? A_GREEN : A_YELLOW, usb_status_str());
        put_str(ram, 24, 52, A_TURQ, "K:");
        put_hex2(ram, 24, 54, A_WHITE, g_usb.last_key_usage);
        if (g_usb.phy_ok && !g_usb.hub_ok) {
            uint32_t slot = beat & 3u;
            if (slot == 1u) {
                put_str(ram, 24, 57, A_TURQ, "E:");
                put_hex2(ram, 24, 59, A_TURQ, g_usb.dbg_step);
                put_hex2(ram, 24, 61, A_TURQ, g_usb.dbg_info);
            } else if (slot == 2u) {
                put_str(ram, 24, 57, A_YELLOW, "U:");
                put_hex4(ram, 24, 59, A_YELLOW, (uint16_t)(USB_DBG >> 16));
            } else if (slot == 3u) {
                uint32_t ust = USB_STATUS;
                uint16_t rc = (uint16_t)((((ust >> 8) & 0xFFu) << 8) | (ust & 0x0Fu));
                put_str(ram, 24, 57, A_PINK, "R:");
                put_hex4(ram, 24, 59, A_PINK, rc);
            } else {
                put_str(ram, 24, 57, A_WHITE, "ID:");
                put_hex4(ram, 24, 60, A_WHITE, g_usb.phy_vid);
            }
        } else if (g_usb.hub_ok && g_usb.kbd_count == 0u && g_usb.mouse_count == 0u) {
            uint32_t slot = beat & 3u;
            if (slot == 0u) {
                put_str(ram, 24, 57, A_TURQ, "1:");
                put_hex4(ram, 24, 59, A_TURQ, g_usb.port_diag[1]);
            } else if (slot == 1u) {
                put_str(ram, 24, 57, A_WHITE, "2:");
                put_hex4(ram, 24, 59, A_WHITE, g_usb.port_diag[2]);
            } else if (slot == 2u) {
                put_str(ram, 24, 57, A_PINK, "3:");
                put_hex4(ram, 24, 59, A_PINK, g_usb.port_diag[3]);
            } else {
                put_str(ram, 24, 57, A_YELLOW, "4:");
                put_hex4(ram, 24, 59, A_YELLOW, g_usb.port_diag[4]);
            }
        } else {
            put_str(ram, 24, 57, A_WHITE, g_usb.phy_ok ? "ID:" : "DB:");
            put_hex4(ram, 24, 60, g_usb.phy_ok ? A_WHITE : A_RED,
                     g_usb.phy_ok ? g_usb.phy_vid : (uint16_t)(USB_DBG & 0xFFFFu));
        }
        put_str(ram, 24, 66, A_WHITE, "B:");
        put_hex8(ram, 24, 68, A_WHITE, beat);
    } else {
        static const uint8_t sw_attr[7] = {
            A_GREEN, A_WHITE, A_RED, A_TURQ, A_YELLOW, A_PINK, A_BLUE
        };
        static const char sw_ch[7] = {'G', 'W', 'R', 'T', 'Y', 'P', 'B'};
        int k;
        if (g_usb.hub_ok && g_usb.kbd_count == 0u && g_usb.mouse_count == 0u) {
            uint32_t slot = beat & 3u;
            uint16_t fnum = (uint16_t)((USB_STATUS >> 16) & 0x7FFu);
            if (slot == 0u) {
                put_str(ram, 24, 12, A_GREEN,  "H:PASS");
                put_str(ram, 24, 19, A_WHITE,  "T:");
                put_hex8(ram, 24, 21, A_WHITE, g_usb.hub_trace);
                put_str(ram, 24, 30, A_YELLOW, "D:");
                put_hex8(ram, 24, 32, A_YELLOW, g_usb.hub_diag2);
                put_str(ram, 24, 41, A_TURQ,   "CK:");
                put_hex4(ram, 24, 44, A_TURQ,  (uint16_t)USB_UCLK);
                put_str(ram, 24, 50, A_GREEN,  "USB:");
                put_str(ram, 24, 54, A_YELLOW, usb_status_str());
                put_str(ram, 24, 58, A_PINK,   "F");
                put_hex4(ram, 24, 59, A_PINK,  fnum);
            } else if (slot == 1u) {
                put_str(ram, 24, 12, A_WHITE,  "3:");
                put_hex4(ram, 24, 14, A_WHITE, g_usb.port_diag[3]);
                put_str(ram, 24, 19, A_WHITE,  "T:");
                put_hex8(ram, 24, 21, A_WHITE, g_usb.port_trace[3]);
                put_str(ram, 24, 30, A_YELLOW, "D:");
                put_hex8(ram, 24, 32, A_YELLOW, g_usb.port_diag2[3]);
                put_str(ram, 24, 41, A_TURQ,   "S:");
                put_hex4(ram, 24, 43, A_TURQ,  g_usb.port_pstat[3]);
                put_str(ram, 24, 49, A_TURQ,   "U:");
                put_hex4(ram, 24, 51, A_TURQ,  g_usb.port_usb_hi[3]);
                put_str(ram, 24, 58, A_PINK,   "F");
                put_hex4(ram, 24, 59, A_PINK,  fnum);
            } else if (slot == 2u) {
                put_str(ram, 24, 12, A_WHITE,  "4:");
                put_hex4(ram, 24, 14, A_WHITE, g_usb.port_diag[4]);
                put_str(ram, 24, 19, A_WHITE,  "T:");
                put_hex8(ram, 24, 21, A_WHITE, g_usb.port_trace[4]);
                put_str(ram, 24, 30, A_YELLOW, "D:");
                put_hex8(ram, 24, 32, A_YELLOW, g_usb.port_diag2[4]);
                put_str(ram, 24, 41, A_TURQ,   "S:");
                put_hex4(ram, 24, 43, A_TURQ,  g_usb.port_pstat[4]);
                put_str(ram, 24, 49, A_TURQ,   "U:");
                put_hex4(ram, 24, 51, A_TURQ,  g_usb.port_usb_hi[4]);
                put_str(ram, 24, 58, A_PINK,   "F");
                put_hex4(ram, 24, 59, A_PINK,  fnum);
            } else {
                put_str(ram, 24, 12, A_WHITE,  "ST:");
                put_hex8(ram, 24, 15, A_WHITE, USB_STATUS);
                put_str(ram, 24, 24, A_TURQ,   "DB:");
                put_hex8(ram, 24, 27, A_TURQ,  USB_DBG);
                put_str(ram, 24, 36, A_YELLOW, "D2:");
                put_hex8(ram, 24, 39, A_YELLOW, USB_DIAG2);
                put_str(ram, 24, 48, A_GREEN,  "CK:");
                put_hex4(ram, 24, 51, A_GREEN, (uint16_t)USB_UCLK);
                put_str(ram, 24, 58, A_PINK,   "F");
                put_hex4(ram, 24, 59, A_PINK,  fnum);
            }
            put_str(ram, 24, 66, A_WHITE, "B:");
            put_hex8(ram, 24, 68, A_WHITE, beat);
        } else {
            put_str(ram, 24, 12, A_WHITE, "30-00");
            put_str(ram, 24, 19, A_TURQ,  "GDS:");
            put_hex4(ram, 24, 23, A_TURQ, (uint16_t)g_tn[1].records_rx);
            put_str(ram, 24, 29, A_YELLOW, "CRC:");
            put_hex4(ram, 24, 33, A_YELLOW, (uint16_t)g_crc_errs);
            put_str(ram, 24, 39, A_GREEN, "USB:");
            put_str(ram, 24, 43, g_usb.kbd_count ? A_GREEN : A_YELLOW, usb_status_str());
            put_str(ram, 24, 46, A_TURQ, "K:");
            put_hex2(ram, 24, 48, A_WHITE, g_usb.last_key_usage);
            for (k = 0; k < 7; k++) {
                ram[24 * 80 + 51 + k * 2] = CELL(sw_attr[k] | A_RI, sw_ch[k]);
                ram[24 * 80 + 52 + k * 2] = CELL(A_WHITE, ' ');
            }
            put_str(ram, 24, 66, A_WHITE, "B:");
            put_hex8(ram, 24, 68, A_WHITE, beat);
        }
    }
}

static void init_head_banner(int h)
{
    volatile uint32_t *ram = DISP_CELL_RAM(DISP_BASE[h]);
    int i;
    DISP_CTRL(DISP_BASE[h])   = DISP_CTRL_OIA_RULE | DISP_CTRL_CURSOR_EN;
    DISP_CURSOR(DISP_BASE[h]) = 0u;
    for (i = 0; i < 25 * 80; i++) ram[i] = CELL(A_GREEN, ' ');

    if (h == 0) {
        put_str(ram, 2, 6, A_WHITE | A_RI, " PANO5250 G2 REV B - H3 DUAL-HEAD + USB HID ");
        put_str(ram, 4, 6, A_TURQ,  "Local IP  : 10.25.50.245   MAC: 02:52:50:00:50:F5");
        put_str(ram, 5, 6, A_TURQ,  "Host S/38 : 10.25.48.233:2333 (IBM-3179-2)");
    } else {
        put_str(ram, 2, 6, A_WHITE | A_RI, " PANO5250 G2 REV B - DVI1 HEAD 1 (30-00) ");
        put_str(ram, 4, 6, A_TURQ,  "Local IP  : 10.25.50.245   MAC: 02:52:50:00:50:F5");
        put_str(ram, 5, 6, A_TURQ,  "Host S/38 : 10.25.48.233:2334 (IBM-3179-2)");
    }
    put_str(ram, 7, 6, A_GREEN, "PHY Scan  : searching MDIO 0..31...");
}

int main(void)
{
    usb_hal_t uhal = {
        uhal_reg_rd, uhal_reg_wr, uhal_xfer,
        uhal_delay_ms, uhal_set_ctrl, uhal_get_status, uhal_get_dbg, uhal_set_ipg, uhal_get_trace, uhal_get_diag2, NULL
    };
    int i, h;
    uint8_t phy_addr = 0xFFu;
    uint16_t phy_id1 = 0u, bmsr = 0u, pssr = 0u;
    uint32_t last_cyc = 0u, beat = 0u;
    uint8_t link_up = 0u;
    const char *spd_str = "NO-LK";

    UART_DIV = 434u;
    uart_puts("\r\nPANO5250 G2 REV B H3 DUAL-HEAD + USB BOOT\r\n");

    g_ms_last_cyc = TIMER_CYCLES_LO;
    init_head_banner(0);
    init_head_banner(1);

    /* Bring up Ethernet PHY via MDIO */
    ETH_CTRL = ETH_CTRL_TX_EN | ETH_CTRL_RX_EN;
    for (i = 0; i < 32; i++) {
        uint16_t id1 = mdio_read((uint8_t)i, 2u);
        if (id1 == 0x0141u) { phy_addr = (uint8_t)i; phy_id1 = id1; break; }
        if (phy_addr == 0xFFu && id1 != 0xFFFFu && id1 != 0x0000u) {
            phy_addr = (uint8_t)i; phy_id1 = id1;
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
    pano5250_mouse_init(&g_mouse);
    for (h = 0; h < 2; h++) {
        ds5250_init(&g_ds[h], DS_MODEL_3179_2, CP_037);
        tn5250_init(&g_tn[h], &g_ds[h], NULL, HEAD_DEV[h], "IBM-3179-2", 37u,
                    tn_tx_cb, &g_sock[h]);
    }

    /* Show initial OIA immediately before USB bring-up */
    render_oia_head(0, spd_str, 0u);
    render_oia_head(1, spd_str, 0u);

    /* Bring up SMSC USB3300 ULPI + USB2514 Hub + HID Boot devices */
    (void)usb_host_init(&g_usb, &uhal, on_usb_key, on_usb_mouse, NULL);
    uart_puts(g_usb.phy_ok ? "USB3300 OK\r\n" : "USB3300 FAIL\r\n");

    for (;;) {
        uint32_t now = TIMER_CYCLES_LO;
        service_net_and_tn5250();
        usb_host_poll(&g_usb, timer_ms());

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
                        g_syn_age[h] = 0u;
                        g_last_gds[h] = 0u;
                        tn5250_init(&g_tn[h], &g_ds[h], NULL, HEAD_DEV[h], "IBM-3179-2", 37u,
                                    tn_tx_cb, &g_sock[h]);
                        g_sock[h] = net_tcp_connect(&g_net, HOST_IP, g_net.peer_mac,
                                                    (uint16_t)(LOCAL_PORT[h] + (beat & 0xFFu)),
                                                    HEAD_PORT[h]);
                    } else if (g_net.sockets[g_sock[h]].state == TCP_SYN_SENT) {
                        g_syn_age[h]++;
                        if (g_syn_age[h] >= 6u) { /* 3-second SYN retry */
                            g_net.sockets[g_sock[h]].state = TCP_CLOSED;
                            g_syn_age[h] = 0u;
                        }
                    } else {
                        g_syn_age[h] = 0u;
                    }
                }
            }

            render_oia_head(0, spd_str, beat);
            render_oia_head(1, spd_str, beat);
        }
    }
}
