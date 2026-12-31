/* SPDX-License-Identifier: MIT */
/* Pano5250 — IBM 3488-style text Setup Mode menu renderer */

#include "pano5250_mem.h"
#include "pano5250_ui.h"

/* Attribute helpers matching RTL pano5250_display cell format:
 * [7:0] glyph, [10:8] color, [11] RI, [12] UL, [13] BL, [14] CS, [15] ND */
#define CELL(attr, ch) ((uint16_t)(((uint16_t)(attr) << 8) | (uint8_t)(ch)))
#define ATTR_GREEN     0x00u
#define ATTR_WHITE     0x01u
#define ATTR_RED       0x02u
#define ATTR_TURQ      0x03u
#define ATTR_YELLOW    0x04u
#define ATTR_BLUE      0x06u
#define ATTR_RI_WHITE  0x09u
#define ATTR_RI_TURQ   0x0Bu
#define ATTR_RI_YELLOW 0x0Cu

/* Font ROM box-drawing indices */
#define GLYPH_DHLINE   0x8Bu
#define GLYPH_DVERT    0x8Cu
#define GLYPH_DTL      0x8Du
#define GLYPH_DTR      0x8Eu
#define GLYPH_DBL      0x8Fu
#define GLYPH_DBR      0x90u
#define GLYPH_OIA_OK   0xA0u

static inline void set_cell(uint16_t *cells16, volatile uint32_t *mmio32, int idx, uint16_t val)
{
#ifdef SETUP_UI_MMIO_ONLY
    (void)cells16;
    mmio32[idx] = (uint32_t)val;
#else
    if (cells16) cells16[idx] = val;
    if (mmio32)  mmio32[idx]  = (uint32_t)val;
#endif
}

static void put_str(uint16_t *cells16, volatile uint32_t *mmio32,
                    int row, int col, uint8_t attr, const char *s)
{
    int idx = row * SETUP_COLS + col;
    while (*s != '\0' && col < SETUP_COLS) {
        set_cell(cells16, mmio32, idx++, CELL(attr, *s++));
        col++;
    }
}

static void fmt_u16(uint16_t v, char *buf, int *pos)
{
    char tmp[6];
    int n = 0;
    if (v == 0u) {
        buf[(*pos)++] = '0';
        return;
    }
    while (v > 0u && n < 5) {
        tmp[n++] = (char)('0' + (v % 10u));
        v = (uint16_t)(v / 10u);
    }
    while (n > 0) buf[(*pos)++] = tmp[--n];
}

static void fmt_ip(const uint8_t ip[4], char buf[16])
{
    int p = 0, i;
    for (i = 0; i < 4; i++) {
        fmt_u16(ip[i], buf, &p);
        if (i < 3) buf[p++] = '.';
    }
    buf[p] = '\0';
}

static int parse_ip(const char *s, uint8_t out[4])
{
    int oct;
    const char *p = s;
    for (oct = 0; oct < 4; oct++) {
        uint32_t v = 0u;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            v = v * 10u + (uint32_t)(*p - '0');
            if (v > 255u) return -1;
            digits++;
            p++;
        }
        if (digits == 0) return -1;
        out[oct] = (uint8_t)v;
        if (oct < 3) {
            if (*p != '.') return -1;
            p++;
        }
    }
    return (*p == '\0') ? 0 : -1;
}

static int parse_port(const char *s, uint16_t *out)
{
    uint32_t v = 0u;
    int digits = 0;
    const char *p = s;
    while (*p >= '0' && *p <= '9') {
        v = v * 10u + (uint32_t)(*p - '0');
        if (v > 65535u) return -1;
        digits++;
        p++;
    }
    if (digits == 0 || v == 0u || *p != '\0') return -1;
    *out = (uint16_t)v;
    return 0;
}

static void draw_box(uint16_t *cells16, volatile uint32_t *mmio32,
                     int r0, int c0, int r1, int c1, uint8_t attr)
{
    int r, c;
    set_cell(cells16, mmio32, r0 * SETUP_COLS + c0, CELL(attr, GLYPH_DTL));
    set_cell(cells16, mmio32, r0 * SETUP_COLS + c1, CELL(attr, GLYPH_DTR));
    set_cell(cells16, mmio32, r1 * SETUP_COLS + c0, CELL(attr, GLYPH_DBL));
    set_cell(cells16, mmio32, r1 * SETUP_COLS + c1, CELL(attr, GLYPH_DBR));
    for (c = c0 + 1; c < c1; c++) {
        set_cell(cells16, mmio32, r0 * SETUP_COLS + c, CELL(attr, GLYPH_DHLINE));
        set_cell(cells16, mmio32, r1 * SETUP_COLS + c, CELL(attr, GLYPH_DHLINE));
    }
    for (r = r0 + 1; r < r1; r++) {
        set_cell(cells16, mmio32, r * SETUP_COLS + c0, CELL(attr, GLYPH_DVERT));
        set_cell(cells16, mmio32, r * SETUP_COLS + c1, CELL(attr, GLYPH_DVERT));
    }
}

void setup_ui_init(setup_ui_t *ui)
{
    memset(ui, 0, sizeof(*ui));
    ui->keyclick     = 1u;
    ui->dhcp         = 1u;
    ui->pu_type      = 1u;
    ui->sap          = 0x04u;
    ui->max_btu      = 1033u;
    ui->host_ip[0]   = 10u; ui->host_ip[1]   = 25u; ui->host_ip[2]   = 48u; ui->host_ip[3]   = 233u;
    ui->host_port    = 2333u;
    ui->static_ip[0] = 10u; ui->static_ip[1] = 25u; ui->static_ip[2] = 50u; ui->static_ip[3] = 246u;
    ui->netmask[0]   = 255u; ui->netmask[1]  = 255u; ui->netmask[2]  = 252u; ui->netmask[3]  = 0u;
    ui->gateway[0]   = 10u; ui->gateway[1]   = 25u; ui->gateway[2]   = 48u; ui->gateway[3]   = 1u;
    ui->dns_ip[0]    = 10u; ui->dns_ip[1]    = 25u; ui->dns_ip[2]    = 48u; ui->dns_ip[3]    = 1u;
    ui->dirty        = 1u;
}

void setup_ui_sync_from_ptcf(setup_ui_t *ui, const ptcf_config_t *cfg)
{
    ui->palette      = (uint8_t)(cfg->palette & 3u);
    ui->scanlines    = (uint8_t)(cfg->scanlines != 0u);
    ui->mode_132     = (uint8_t)(cfg->mode_132 != 0u);
    ui->cursor_blk   = (uint8_t)(cfg->cursor_blk != 0u);
    ui->keyclick     = (uint8_t)(cfg->keyclick != 0u);
    ui->debug_oia    = (uint8_t)(cfg->debug_oia != 0u);
    ui->kbd_122      = (uint8_t)(cfg->kbd_122 != 0u);
    ui->codepage_idx = (uint8_t)(cfg->codepage % 7u);
    ui->dhcp         = (uint8_t)(cfg->use_dhcp != 0u);
    ui->transport    = (uint8_t)(cfg->profiles[0].xport & 3u);
    ui->pu_type      = (uint8_t)(cfg->profiles[0].pu_type != 0u);
    ui->sap          = cfg->profiles[0].local_sap;
    ui->max_btu      = cfg->profiles[0].max_btu ? cfg->profiles[0].max_btu : 1033u;
    ui->print_mode   = (uint8_t)(cfg->profiles[0].print_mode != 0u);
    ui->host_port    = cfg->profiles[0].host_port ? cfg->profiles[0].host_port : 2333u;
    memcpy(ui->static_ip, cfg->static_ip, 4);
    memcpy(ui->netmask,   cfg->netmask,   4);
    memcpy(ui->gateway,   cfg->gateway,   4);
    memcpy(ui->dns_ip,    cfg->dns_ip,    4);
    memcpy(ui->host_ip,   cfg->profiles[0].host_ip, 4);
}

void setup_ui_sync_to_ptcf(const setup_ui_t *ui, ptcf_config_t *cfg)
{
    cfg->palette    = (uint8_t)(ui->palette & 3u);
    cfg->scanlines  = ui->scanlines;
    cfg->mode_132   = ui->mode_132;
    cfg->cursor_blk = ui->cursor_blk;
    cfg->keyclick   = ui->keyclick;
    cfg->debug_oia  = ui->debug_oia;
    cfg->kbd_122    = ui->kbd_122;
    cfg->codepage   = (uint8_t)(ui->codepage_idx % 7u);
    cfg->use_dhcp   = ui->dhcp;
    memcpy(cfg->static_ip, ui->static_ip, 4);
    memcpy(cfg->netmask,   ui->netmask,   4);
    memcpy(cfg->gateway,   ui->gateway,   4);
    memcpy(cfg->dns_ip,    ui->dns_ip,    4);
    cfg->profiles[0].xport      = (uint8_t)(ui->transport & 3u);
    cfg->profiles[0].pu_type    = ui->pu_type;
    cfg->profiles[0].local_sap  = ui->sap;
    cfg->profiles[0].max_btu    = ui->max_btu;
    cfg->profiles[0].print_mode = ui->print_mode;
    cfg->profiles[0].host_port  = ui->host_port;
    memcpy(cfg->profiles[0].host_ip, ui->host_ip, 4);
}

static uint8_t page_item_count(setup_page_t page)
{
    switch (page) {
        case SETUP_PAGE_MAIN:     return 6;
        case SETUP_PAGE_SESSIONS: return 4;
        case SETUP_PAGE_NETWORK:  return 6;
        case SETUP_PAGE_SNA_DLSW: return 2;
        case SETUP_PAGE_DISPLAY:  return 6;
        case SETUP_PAGE_KEYBOARD: return 2;
        case SETUP_PAGE_PRINTER:  return 1;
        default:                  return 1;
    }
}

static void start_edit_ip(setup_ui_t *ui, const uint8_t ip[4])
{
    fmt_ip(ip, ui->edit_buf);
    ui->edit_len    = (uint8_t)strlen(ui->edit_buf);
    ui->edit_active = 1u;
    ui->status_kind = 0u;
}

static void start_edit_port(setup_ui_t *ui, uint16_t port)
{
    int p = 0;
    fmt_u16(port, ui->edit_buf, &p);
    ui->edit_buf[p] = '\0';
    ui->edit_len    = (uint8_t)p;
    ui->edit_active = 1u;
    ui->status_kind = 0u;
}

static void commit_edit(setup_ui_t *ui)
{
    uint8_t ip[4];
    uint16_t port = 0u;
    int ok = 0;
    ui->edit_buf[ui->edit_len] = '\0';
    ui->edit_active = 0u;

    if (ui->page == SETUP_PAGE_SESSIONS) {
        if (ui->cursor_item == 2u) {
            if (parse_ip(ui->edit_buf, ip) == 0) {
                memcpy(ui->host_ip, ip, 4);
                ok = 1;
            }
        } else if (ui->cursor_item == 3u) {
            if (parse_port(ui->edit_buf, &port) == 0) {
                ui->host_port = port;
                ok = 1;
            }
        }
    } else if (ui->page == SETUP_PAGE_NETWORK && !ui->dhcp) {
        if (parse_ip(ui->edit_buf, ip) == 0) {
            if (ui->cursor_item == 2u) memcpy(ui->static_ip, ip, 4);
            else if (ui->cursor_item == 3u) memcpy(ui->netmask, ip, 4);
            else if (ui->cursor_item == 4u) memcpy(ui->gateway, ip, 4);
            else if (ui->cursor_item == 5u) memcpy(ui->dns_ip, ip, 4);
            ok = 1;
        }
    }
    ui->status_kind = ok ? 0u : 3u;
}

void setup_ui_handle_char(setup_ui_t *ui, char ch)
{
    if (!ui->edit_active) return;
    if (ui->edit_len >= (uint8_t)(sizeof(ui->edit_buf) - 1u)) return;
    if (ch >= '0' && ch <= '9') {
        ui->edit_buf[ui->edit_len++] = ch;
        ui->edit_buf[ui->edit_len]   = '\0';
        ui->dirty = 1u;
    } else if (ch == '.' && !(ui->page == SETUP_PAGE_SESSIONS && ui->cursor_item == 3u)) {
        ui->edit_buf[ui->edit_len++] = ch;
        ui->edit_buf[ui->edit_len]   = '\0';
        ui->dirty = 1u;
    }
}

void setup_ui_handle_key(setup_ui_t *ui, setup_key_t key)
{
    uint8_t n = page_item_count(ui->page);
    ui->dirty = 1u;

    if (ui->edit_active) {
        if (key == SETUP_KEY_ENTER) {
            commit_edit(ui);
        } else if (key == SETUP_KEY_ESC) {
            ui->edit_active = 0u;
            ui->status_kind = 0u;
        } else if (key == SETUP_KEY_BACKSPACE) {
            if (ui->edit_len > 0u) {
                ui->edit_len--;
                ui->edit_buf[ui->edit_len] = '\0';
            }
        }
        return;
    }

    switch (key) {
        case SETUP_KEY_UP:
            ui->cursor_item = (ui->cursor_item == 0u) ? (uint8_t)(n - 1u) : (uint8_t)(ui->cursor_item - 1u);
            return;
        case SETUP_KEY_DOWN:
            ui->cursor_item = (uint8_t)((ui->cursor_item + 1u) % n);
            return;
        case SETUP_KEY_ESC:
            if (ui->page != SETUP_PAGE_MAIN) {
                ui->page = SETUP_PAGE_MAIN;
                ui->cursor_item = 0u;
                ui->status_kind = 0u;
            } else {
                ui->exit_req = 1u;
            }
            return;
        case SETUP_KEY_F3_EXIT:
            ui->exit_req = 1u;
            return;
        case SETUP_KEY_F10_SAVE:
            ui->save_req = 1u;
            return;
        case SETUP_KEY_ENTER:
        case SETUP_KEY_RIGHT:
        case SETUP_KEY_LEFT:
            break;
        default:
            return;
    }

    if (ui->page == SETUP_PAGE_MAIN) {
        if (key == SETUP_KEY_ENTER) {
            ui->page = (setup_page_t)(SETUP_PAGE_SESSIONS + ui->cursor_item);
            ui->cursor_item = 0u;
            ui->status_kind = 0u;
        }
        return;
    }

    if (ui->page == SETUP_PAGE_DISPLAY) {
        switch (ui->cursor_item) {
            case 0: ui->palette    = (uint8_t)((ui->palette + (key == SETUP_KEY_LEFT ? 3 : 1)) & 3); break;
            case 1: ui->scanlines  = (uint8_t)(ui->scanlines ^ 1); break;
            case 2: ui->mode_132   = (uint8_t)(ui->mode_132 ^ 1); break;
            case 3: ui->cursor_blk = (uint8_t)(ui->cursor_blk ^ 1); break;
            case 4: ui->keyclick   = (uint8_t)(ui->keyclick ^ 1); break;
            case 5: ui->debug_oia  = (uint8_t)(ui->debug_oia ^ 1); break;
            default: break;
        }
    } else if (ui->page == SETUP_PAGE_KEYBOARD) {
        if (ui->cursor_item == 0u) ui->kbd_122 = (uint8_t)(ui->kbd_122 ^ 1);
        else ui->codepage_idx = (uint8_t)((ui->codepage_idx + (key == SETUP_KEY_LEFT ? 6 : 1)) % 7);
    } else if (ui->page == SETUP_PAGE_NETWORK) {
        if (ui->cursor_item == 0u) {
            ui->dhcp = (uint8_t)(ui->dhcp ^ 1);
        } else if (ui->cursor_item == 1u) {
            ui->transport = (uint8_t)((ui->transport + (key == SETUP_KEY_LEFT ? 3 : 1)) & 3);
        } else if (key == SETUP_KEY_ENTER && !ui->dhcp) {
            if (ui->cursor_item == 2u) start_edit_ip(ui, ui->static_ip);
            else if (ui->cursor_item == 3u) start_edit_ip(ui, ui->netmask);
            else if (ui->cursor_item == 4u) start_edit_ip(ui, ui->gateway);
            else if (ui->cursor_item == 5u) start_edit_ip(ui, ui->dns_ip);
        }
    } else if (ui->page == SETUP_PAGE_SNA_DLSW) {
        if (ui->cursor_item == 0u) {
            ui->pu_type = (uint8_t)(ui->pu_type ^ 1);
        } else {
            if (ui->max_btu == 521u) ui->max_btu = 1033u;
            else if (ui->max_btu == 1033u) ui->max_btu = 2057u;
            else ui->max_btu = 521u;
        }
    } else if (ui->page == SETUP_PAGE_PRINTER) {
        ui->print_mode = (uint8_t)(ui->print_mode ^ 1);
    } else if (ui->page == SETUP_PAGE_SESSIONS) {
        if (ui->cursor_item == 0u) {
            ui->active_sess = (uint8_t)((ui->active_sess + 1u) & 7u);
        } else if (ui->cursor_item == 1u) {
            ui->transport = (uint8_t)((ui->transport + 1u) & 3u);
        } else if (key == SETUP_KEY_ENTER) {
            if (ui->cursor_item == 2u) start_edit_ip(ui, ui->host_ip);
            else if (ui->cursor_item == 3u) start_edit_port(ui, ui->host_port);
        }
    }
}

static void render_ip_row(const setup_ui_t *ui, uint16_t *cells16,
                          volatile uint32_t *mmio32, int row, uint8_t item_idx,
                          const char *label, const uint8_t ip[4], uint8_t editable)
{
    char buf[20];
    uint8_t la = (ui->cursor_item == item_idx) ? ATTR_RI_TURQ : ATTR_GREEN;
    put_str(cells16, mmio32, row, 10, la, label);
    if (ui->edit_active && ui->cursor_item == item_idx) {
        put_str(cells16, mmio32, row, 26, ATTR_RI_YELLOW, ui->edit_buf);
        set_cell(cells16, mmio32, row * SETUP_COLS + 26 + ui->edit_len, CELL(ATTR_RI_YELLOW, '_'));
    } else {
        fmt_ip(ip, buf);
        put_str(cells16, mmio32, row, 26, editable ? ATTR_YELLOW : ATTR_TURQ, buf);
    }
}

static void setup_ui_render_impl(const setup_ui_t *ui,
                                 uint16_t *cells16,
                                 volatile uint32_t *mmio32)
{
    static const char *const main_items[6] = {
        "1. Session Profiles (1-8)",
        "2. Network (IP / DHCP / Transport)",
        "3. SNA / DLSw Controller",
        "4. Display (Palette / Scanline / Debug)",
        "5. Keyboard & EBCDIC Codepage",
        "6. Printer Output (LPR / TCP 9100)"
    };
    static const char *const pal_names[4]   = { "7-COLOR", "GREEN P39", "AMBER", "MONO WHITE" };
    static const char *const cp_names[7]    = { "CP037", "CP1140", "CP500", "CP285", "CP273", "CP297", "CP1148" };
    static const char *const xport_names[4] = { "TN5250E", "TN5250S", "DLSW", "RAW LLC2" };
    int i;
    char pbuf[16];

    for (i = 0; i < SETUP_ROWS * SETUP_COLS; i++) {
        set_cell(cells16, mmio32, i, CELL(ATTR_GREEN, ' '));
    }

    draw_box(cells16, mmio32, 1, 2, 22, 77, ATTR_BLUE);
    put_str(cells16, mmio32, 1, 34, ATTR_RI_WHITE, " SETUP MODE ");

    if (ui->page == SETUP_PAGE_MAIN) {
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Select a configuration category:");
        for (i = 0; i < 6; i++) {
            uint8_t a = (ui->cursor_item == (uint8_t)i) ? ATTR_RI_TURQ : ATTR_GREEN;
            put_str(cells16, mmio32, 6 + i * 2, 10, a, main_items[i]);
        }
    } else if (ui->page == SETUP_PAGE_DISPLAY) {
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Display Settings:");
        put_str(cells16, mmio32, 6, 10, ui->cursor_item == 0 ? ATTR_RI_TURQ : ATTR_GREEN, "Palette     :");
        put_str(cells16, mmio32, 6, 26, ATTR_YELLOW, pal_names[ui->palette & 3]);
        put_str(cells16, mmio32, 8, 10, ui->cursor_item == 1 ? ATTR_RI_TURQ : ATTR_GREEN, "Scanlines   :");
        put_str(cells16, mmio32, 8, 26, ATTR_YELLOW, ui->scanlines ? "ON" : "OFF");
        put_str(cells16, mmio32, 10, 10, ui->cursor_item == 2 ? ATTR_RI_TURQ : ATTR_GREEN, "Default Grid:");
        put_str(cells16, mmio32, 10, 26, ATTR_YELLOW, ui->mode_132 ? "28x132" : "25x80");
        put_str(cells16, mmio32, 12, 10, ui->cursor_item == 3 ? ATTR_RI_TURQ : ATTR_GREEN, "Cursor Style:");
        put_str(cells16, mmio32, 12, 26, ATTR_YELLOW, ui->cursor_blk ? "BLOCK" : "UNDERLINE");
        put_str(cells16, mmio32, 14, 10, ui->cursor_item == 4 ? ATTR_RI_TURQ : ATTR_GREEN, "Keyclick    :");
        put_str(cells16, mmio32, 14, 26, ATTR_YELLOW, ui->keyclick ? "ON" : "OFF");
        put_str(cells16, mmio32, 16, 10, ui->cursor_item == 5 ? ATTR_RI_TURQ : ATTR_GREEN, "Debug OIA   :");
        put_str(cells16, mmio32, 16, 26, ATTR_YELLOW, ui->debug_oia ? "ON" : "OFF");
    } else if (ui->page == SETUP_PAGE_KEYBOARD) {
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Keyboard & Codepage Settings:");
        put_str(cells16, mmio32, 6, 10, ui->cursor_item == 0 ? ATTR_RI_TURQ : ATTR_GREEN, "Keyboard    :");
        put_str(cells16, mmio32, 6, 26, ATTR_YELLOW, ui->kbd_122 ? "IBM 122-KEY" : "PC 104-KEY");
        put_str(cells16, mmio32, 8, 10, ui->cursor_item == 1 ? ATTR_RI_TURQ : ATTR_GREEN, "Codepage    :");
        put_str(cells16, mmio32, 8, 26, ATTR_YELLOW, cp_names[ui->codepage_idx % 7]);
    } else if (ui->page == SETUP_PAGE_NETWORK) {
        const uint8_t *show_ip   = ui->dhcp ? ui->live_ip   : ui->static_ip;
        const uint8_t *show_mask = ui->dhcp ? ui->live_mask : ui->netmask;
        const uint8_t *show_gw   = ui->dhcp ? ui->live_gw   : ui->gateway;
        const uint8_t *show_dns  = ui->dhcp ? ui->live_dns  : ui->dns_ip;
        uint8_t ed = (uint8_t)(!ui->dhcp);
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Network Settings:");
        put_str(cells16, mmio32, 6, 10, ui->cursor_item == 0 ? ATTR_RI_TURQ : ATTR_GREEN, "IP Mode     :");
        put_str(cells16, mmio32, 6, 26, ATTR_YELLOW, ui->dhcp ? "DHCP" : "STATIC");
        put_str(cells16, mmio32, 8, 10, ui->cursor_item == 1 ? ATTR_RI_TURQ : ATTR_GREEN, "Transport   :");
        put_str(cells16, mmio32, 8, 26, ATTR_YELLOW, xport_names[ui->transport & 3]);
        render_ip_row(ui, cells16, mmio32, 10, 2u, "IP Address  :", show_ip,   ed);
        render_ip_row(ui, cells16, mmio32, 12, 3u, "Netmask     :", show_mask, ed);
        render_ip_row(ui, cells16, mmio32, 14, 4u, "Gateway     :", show_gw,   ed);
        render_ip_row(ui, cells16, mmio32, 16, 5u, "DNS Server  :", show_dns,  ed);
        if (ui->dhcp) {
            put_str(cells16, mmio32, 18, 10, ATTR_WHITE, "(Set IP Mode to STATIC to edit addresses)");
        }
    } else if (ui->page == SETUP_PAGE_SNA_DLSW) {
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "SNA / DLSw Controller Settings:");
        put_str(cells16, mmio32, 6, 10, ui->cursor_item == 0 ? ATTR_RI_TURQ : ATTR_GREEN, "PU Profile  :");
        put_str(cells16, mmio32, 6, 26, ATTR_YELLOW, ui->pu_type ? "PU 2.1 (5494 XID3)" : "PU 2.0 (5394 XID0)");
        put_str(cells16, mmio32, 8, 10, ui->cursor_item == 1 ? ATTR_RI_TURQ : ATTR_GREEN, "Max BTU     :");
        put_str(cells16, mmio32, 8, 26, ATTR_YELLOW,
                ui->max_btu == 521 ? "521" : (ui->max_btu == 1033 ? "1033" : "2057"));
    } else if (ui->page == SETUP_PAGE_PRINTER) {
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Printer Output Settings:");
        put_str(cells16, mmio32, 6, 10, ATTR_RI_TURQ, "Spool Target:");
        put_str(cells16, mmio32, 6, 26, ATTR_YELLOW, ui->print_mode ? "RAW TCP 9100" : "LPR RFC1179 (515)");
    } else {
        int pp = 0;
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Session Profiles (Fallback / Static):");
        put_str(cells16, mmio32, 6, 10, ui->cursor_item == 0 ? ATTR_RI_TURQ : ATTR_GREEN, "Active Sess :");
        set_cell(cells16, mmio32, 6 * SETUP_COLS + 26, CELL(ATTR_YELLOW, (char)('1' + (ui->active_sess & 7))));
        put_str(cells16, mmio32, 8, 10, ui->cursor_item == 1 ? ATTR_RI_TURQ : ATTR_GREEN, "Transport   :");
        put_str(cells16, mmio32, 8, 26, ATTR_YELLOW, xport_names[ui->transport & 3]);
        render_ip_row(ui, cells16, mmio32, 10, 2u, "Host IP     :", ui->host_ip, 1u);
        put_str(cells16, mmio32, 12, 10, ui->cursor_item == 3 ? ATTR_RI_TURQ : ATTR_GREEN, "Host Port   :");
        if (ui->edit_active && ui->cursor_item == 3u) {
            put_str(cells16, mmio32, 12, 26, ATTR_RI_YELLOW, ui->edit_buf);
            set_cell(cells16, mmio32, 12 * SETUP_COLS + 26 + ui->edit_len, CELL(ATTR_RI_YELLOW, '_'));
        } else {
            fmt_u16(ui->host_port, pbuf, &pp);
            pbuf[pp] = '\0';
            put_str(cells16, mmio32, 12, 26, ATTR_YELLOW, pbuf);
        }
        put_str(cells16, mmio32, 15, 10, ATTR_TURQ, "Provisioning:");
        if (ui->broker_active) {
            char bp[20];
            int bpos = 0;
            fmt_ip(ui->broker_ip, bp);
            put_str(cells16, mmio32, 15, 26, ATTR_GREEN, "PANOS38 ");
            put_str(cells16, mmio32, 15, 34, ATTR_GREEN, bp);
            bpos = (int)strlen(bp);
            set_cell(cells16, mmio32, 15 * SETUP_COLS + 34 + bpos, CELL(ATTR_GREEN, ':'));
            pp = 0;
            fmt_u16(ui->broker_port, pbuf, &pp);
            pbuf[pp] = '\0';
            put_str(cells16, mmio32, 15, 35 + bpos, ATTR_GREEN, pbuf);
        } else {
            put_str(cells16, mmio32, 15, 26, ATTR_WHITE, "FLASH / STATIC");
        }
    }

    if (ui->edit_active) {
        put_str(cells16, mmio32, 20, 6, ATTR_WHITE, "Type digits/dot  Backspace=Del  Enter=Accept  Esc=Cancel");
    } else {
        put_str(cells16, mmio32, 20, 6, ATTR_WHITE, "Up/Down=Move  Enter/Left/Right=Change  F10=Save  F3/Esc=Back");
    }

    /* Clean OIA row 24 */
    set_cell(cells16, mmio32, 24 * SETUP_COLS + 1, CELL(ATTR_WHITE, GLYPH_OIA_OK));
    put_str(cells16, mmio32, 24, 3, ATTR_WHITE, "SETUP");
    if (ui->status_kind == 1u) {
        put_str(cells16, mmio32, 24, 10, ATTR_YELLOW, "SAVED TO FLASH");
    } else if (ui->status_kind == 2u) {
        put_str(cells16, mmio32, 24, 10, ATTR_RED, "FLASH ERROR");
    } else if (ui->status_kind == 3u) {
        put_str(cells16, mmio32, 24, 10, ATTR_RED, "INVALID INPUT");
    }
}

void setup_ui_render(const setup_ui_t *ui, uint16_t cells[SETUP_ROWS * SETUP_COLS])
{
    setup_ui_render_impl(ui, cells, 0);
}

void setup_ui_render_mmio(const setup_ui_t *ui, volatile uint32_t *mmio_cells)
{
    setup_ui_render_impl(ui, 0, mmio_cells);
}
