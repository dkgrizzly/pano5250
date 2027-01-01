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
    ui->host_ip[0]   = 10u; ui->host_ip[1]   = 25u; ui->host_ip[2]   = 50u; ui->host_ip[3]   = 111u;
    ui->host_port    = 2323u;
    for (int s = 0; s < 4; s++) {
        ui->sess_enabled[s]   = 1u;
        ui->sess_host_ip[s][0] = 10u;
        ui->sess_host_ip[s][1] = 25u;
        ui->sess_host_ip[s][2] = 50u;
        ui->sess_host_ip[s][3] = 111u;
        ui->sess_host_port[s] = (s == 0) ? 2323u : 5250u;
        ui->sess_mode_132[s]  = 0u;
        if (s == 0) {
            memcpy(ui->sess_devname[s], "CON00", 6);
        } else {
            memcpy(ui->sess_devname[s], "DSP00", 6);
            ui->sess_devname[s][4] = (char)('1' + s);
        }
    }
    ui->pr_enabled    = 0u;
    ui->pr_host_ip[0] = 10u; ui->pr_host_ip[1] = 25u; ui->pr_host_ip[2] = 50u; ui->pr_host_ip[3] = 111u;
    ui->pr_host_port  = 5250u;
    memcpy(ui->pr_devname, "PRT01", 6);
    ui->pr_port       = 515u;
    memcpy(ui->pr_queue, "lp", 3);
    ui->static_ip[0] = 10u; ui->static_ip[1] = 25u; ui->static_ip[2] = 50u; ui->static_ip[3] = 246u;
    ui->netmask[0]   = 255u; ui->netmask[1]  = 255u; ui->netmask[2]  = 252u; ui->netmask[3]  = 0u;
    ui->gateway[0]   = 10u; ui->gateway[1]   = 25u; ui->gateway[2]   = 48u; ui->gateway[3]   = 1u;
    ui->dns_ip[0]    = 10u; ui->dns_ip[1]    = 25u; ui->dns_ip[2]    = 48u; ui->dns_ip[3]    = 1u;
    ui->dirty        = 1u;
}

void setup_ui_sync_from_ptcf(setup_ui_t *ui, const ptcf_config_t *cfg)
{
    int s;
    ui->palette      = (uint8_t)(cfg->palette & 3u);
    ui->video_mode   = (uint8_t)PTCF_VMODE_GET(cfg);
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
    ui->host_port    = cfg->profiles[0].host_port ? cfg->profiles[0].host_port : 2323u;
    memcpy(ui->static_ip, cfg->static_ip, 4);
    memcpy(ui->netmask,   cfg->netmask,   4);
    memcpy(ui->gateway,   cfg->gateway,   4);
    memcpy(ui->dns_ip,    cfg->dns_ip,    4);
    memcpy(ui->host_ip,   cfg->profiles[0].host_ip, 4);

    for (s = 0; s < 4; s++) {
        ui->sess_enabled[s]  = (uint8_t)(cfg->profiles[s].enabled != 0u);
        memcpy(ui->sess_host_ip[s], cfg->profiles[s].host_ip, 4);
        ui->sess_host_port[s] = cfg->profiles[s].host_port ? cfg->profiles[s].host_port : (s == 0 ? 2323u : 5250u);
        memcpy(ui->sess_devname[s], cfg->profiles[s].devname, sizeof(ui->sess_devname[s]));
        ui->sess_devname[s][10] = '\0';
        ui->sess_mode_132[s] = (uint8_t)PTCF_PROF_132_GET(cfg, (uint8_t)s);
    }

    ui->pr_enabled   = (uint8_t)(cfg->profiles[4].enabled != 0u);
    memcpy(ui->pr_host_ip, cfg->profiles[4].host_ip, 4);
    ui->pr_host_port = cfg->profiles[4].host_port ? cfg->profiles[4].host_port : 5250u;
    memcpy(ui->pr_devname, cfg->profiles[4].devname, sizeof(ui->pr_devname));
    ui->pr_devname[10] = '\0';
    ui->print_mode   = (uint8_t)(cfg->profiles[4].print_mode != 0u);
    memcpy(ui->pr_ip, cfg->profiles[4].print_ip, 4);
    ui->pr_port      = cfg->profiles[4].print_port ? cfg->profiles[4].print_port : (ui->print_mode ? 9100u : 515u);
    memcpy(ui->pr_queue, cfg->profiles[4].print_queue, sizeof(ui->pr_queue));
    ui->pr_queue[15] = '\0';
    if (ui->pr_queue[0] == '\0') memcpy(ui->pr_queue, "lp", 3);
}

void setup_ui_sync_to_ptcf(const setup_ui_t *ui, ptcf_config_t *cfg)
{
    int s;
    cfg->palette    = (uint8_t)(ui->palette & 3u);
    PTCF_VMODE_SET(cfg, ui->video_mode);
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

    for (s = 0; s < 4; s++) {
        cfg->profiles[s].enabled    = ui->sess_enabled[s];
        cfg->profiles[s].is_printer = 0u;
        cfg->profiles[s].xport      = (uint8_t)(ui->transport & 3u);
        memcpy(cfg->profiles[s].host_ip, ui->sess_host_ip[s], 4);
        cfg->profiles[s].host_port  = ui->sess_host_port[s];
        memcpy(cfg->profiles[s].devname, ui->sess_devname[s], sizeof(cfg->profiles[s].devname));
        cfg->profiles[s].devname[10] = '\0';
        PTCF_PROF_132_SET(cfg, (uint8_t)s, ui->sess_mode_132[s]);
    }
    /* Keep backward compatibility when a caller edited legacy top-level host_ip/host_port */
    if (memcmp(ui->host_ip, cfg->profiles[0].host_ip, 4) != 0 && ui->sess_host_ip[0][0] == 10u &&
        ui->sess_host_ip[0][1] == 25u && ui->sess_host_ip[0][2] == 50u && ui->sess_host_ip[0][3] == 111u) {
        memcpy(cfg->profiles[0].host_ip, ui->host_ip, 4);
    }
    if (ui->host_port != cfg->profiles[0].host_port && ui->sess_host_port[0] == 2323u) {
        cfg->profiles[0].host_port = ui->host_port;
    }

    cfg->profiles[4].enabled    = ui->pr_enabled;
    cfg->profiles[4].is_printer = 1u;
    memcpy(cfg->profiles[4].host_ip, ui->pr_host_ip, 4);
    cfg->profiles[4].host_port  = ui->pr_host_port;
    memcpy(cfg->profiles[4].devname, ui->pr_devname, sizeof(cfg->profiles[4].devname));
    cfg->profiles[4].devname[10] = '\0';
    cfg->profiles[4].print_mode = ui->print_mode;
    memcpy(cfg->profiles[4].print_ip, ui->pr_ip, 4);
    cfg->profiles[4].print_port = ui->pr_port;
    memcpy(cfg->profiles[4].print_queue, ui->pr_queue, sizeof(cfg->profiles[4].print_queue));
    cfg->profiles[4].print_queue[15] = '\0';
}

static uint8_t page_item_count(setup_page_t page)
{
    switch (page) {
        case SETUP_PAGE_MAIN:     return 6;
        case SETUP_PAGE_SESSIONS: return 6;
        case SETUP_PAGE_NETWORK:  return 6;
        case SETUP_PAGE_SNA_DLSW: return 2;
        case SETUP_PAGE_DISPLAY:  return 7;
        case SETUP_PAGE_KEYBOARD: return 2;
        case SETUP_PAGE_PRINTER:  return 8;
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

static void start_edit_text(setup_ui_t *ui, const char *s, uint8_t max_len)
{
    uint8_t n = 0u;
    while (s[n] != '\0' && n < max_len && n < (uint8_t)(sizeof(ui->edit_buf) - 1u)) {
        ui->edit_buf[n] = s[n];
        n++;
    }
    ui->edit_buf[n] = '\0';
    ui->edit_len    = n;
    ui->edit_active = 1u;
    ui->status_kind = 0u;
}

static uint8_t is_text_edit_field(const setup_ui_t *ui)
{
    if (ui->page == SETUP_PAGE_SESSIONS && ui->cursor_item == 4u) return 1u;
    if (ui->page == SETUP_PAGE_PRINTER && (ui->cursor_item == 3u || ui->cursor_item == 7u)) return 1u;
    return 0u;
}

static uint8_t is_port_edit_field(const setup_ui_t *ui)
{
    if (ui->page == SETUP_PAGE_SESSIONS && ui->cursor_item == 3u) return 1u;
    if (ui->page == SETUP_PAGE_PRINTER && (ui->cursor_item == 2u || ui->cursor_item == 6u)) return 1u;
    return 0u;
}

static void commit_edit(setup_ui_t *ui)
{
    uint8_t ip[4];
    uint16_t port = 0u;
    uint8_t s = (uint8_t)(ui->active_sess & 3u);
    int ok = 0;
    ui->edit_buf[ui->edit_len] = '\0';
    ui->edit_active = 0u;

    if (ui->page == SETUP_PAGE_SESSIONS) {
        if (ui->cursor_item == 2u) {
            if (parse_ip(ui->edit_buf, ip) == 0) {
                memcpy(ui->sess_host_ip[s], ip, 4);
                if (s == 0u) memcpy(ui->host_ip, ip, 4);
                ok = 1;
            }
        } else if (ui->cursor_item == 3u) {
            if (parse_port(ui->edit_buf, &port) == 0) {
                ui->sess_host_port[s] = port;
                if (s == 0u) ui->host_port = port;
                ok = 1;
            }
        } else if (ui->cursor_item == 4u) {
            if (ui->edit_len <= 10u) {
                memcpy(ui->sess_devname[s], ui->edit_buf, ui->edit_len + 1u);
                ok = 1;
            }
        }
    } else if (ui->page == SETUP_PAGE_PRINTER) {
        if (ui->cursor_item == 1u) {
            if (parse_ip(ui->edit_buf, ip) == 0) {
                memcpy(ui->pr_host_ip, ip, 4);
                ok = 1;
            }
        } else if (ui->cursor_item == 2u) {
            if (parse_port(ui->edit_buf, &port) == 0) {
                ui->pr_host_port = port;
                ok = 1;
            }
        } else if (ui->cursor_item == 3u) {
            if (ui->edit_len <= 10u) {
                memcpy(ui->pr_devname, ui->edit_buf, ui->edit_len + 1u);
                ok = 1;
            }
        } else if (ui->cursor_item == 5u) {
            if (parse_ip(ui->edit_buf, ip) == 0) {
                memcpy(ui->pr_ip, ip, 4);
                ok = 1;
            }
        } else if (ui->cursor_item == 6u) {
            if (parse_port(ui->edit_buf, &port) == 0) {
                ui->pr_port = port;
                ok = 1;
            }
        } else if (ui->cursor_item == 7u) {
            if (ui->edit_len > 0u && ui->edit_len <= 15u) {
                memcpy(ui->pr_queue, ui->edit_buf, ui->edit_len + 1u);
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
    uint8_t is_txt = is_text_edit_field(ui);
    if (!ui->edit_active) return;
    if (ui->edit_len >= (uint8_t)(sizeof(ui->edit_buf) - 1u)) return;
    if (is_txt) {
        uint8_t max_len = (ui->page == SETUP_PAGE_PRINTER && ui->cursor_item == 7u) ? 15u : 10u;
        if (ui->edit_len >= max_len) return;
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-') {
            if (max_len == 10u && ch >= 'a' && ch <= 'z') ch = (char)(ch - ('a' - 'A'));
            ui->edit_buf[ui->edit_len++] = ch;
            ui->edit_buf[ui->edit_len]   = '\0';
            ui->dirty = 1u;
        }
        return;
    }
    if (ch >= '0' && ch <= '9') {
        ui->edit_buf[ui->edit_len++] = ch;
        ui->edit_buf[ui->edit_len]   = '\0';
        ui->dirty = 1u;
    } else if (ch == '.' && !is_port_edit_field(ui)) {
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
        case SETUP_KEY_VIDEO_CYCLE:
            if (ui->page == SETUP_PAGE_MAIN) {
                ui->video_mode = (uint8_t)((ui->video_mode + 1u) & 3u);
            }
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
            case 6: ui->video_mode = (uint8_t)((ui->video_mode + (key == SETUP_KEY_LEFT ? 3u : 1u)) & 3u); break;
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
        if (ui->cursor_item == 0u) {
            ui->pr_enabled = (uint8_t)(ui->pr_enabled ^ 1u);
        } else if (ui->cursor_item == 4u) {
            ui->print_mode = (uint8_t)(ui->print_mode ^ 1u);
            ui->pr_port    = ui->print_mode ? 9100u : 515u;
        } else if (key == SETUP_KEY_ENTER) {
            if (ui->cursor_item == 1u) start_edit_ip(ui, ui->pr_host_ip);
            else if (ui->cursor_item == 2u) start_edit_port(ui, ui->pr_host_port);
            else if (ui->cursor_item == 3u) start_edit_text(ui, ui->pr_devname, 10u);
            else if (ui->cursor_item == 5u) start_edit_ip(ui, ui->pr_ip);
            else if (ui->cursor_item == 6u) start_edit_port(ui, ui->pr_port);
            else if (ui->cursor_item == 7u) start_edit_text(ui, ui->pr_queue, 15u);
        }
    } else if (ui->page == SETUP_PAGE_SESSIONS) {
        uint8_t s = (uint8_t)(ui->active_sess & 3u);
        if (ui->cursor_item == 0u) {
            ui->active_sess = (uint8_t)((s + (key == SETUP_KEY_LEFT ? 3u : 1u)) & 3u);
        } else if (ui->cursor_item == 1u) {
            ui->sess_enabled[s] = (uint8_t)(ui->sess_enabled[s] ^ 1u);
        } else if (ui->cursor_item == 5u) {
            ui->sess_mode_132[s] = (uint8_t)(ui->sess_mode_132[s] ^ 1u);
        } else if (key == SETUP_KEY_ENTER) {
            if (ui->cursor_item == 2u) start_edit_ip(ui, ui->sess_host_ip[s]);
            else if (ui->cursor_item == 3u) start_edit_port(ui, ui->sess_host_port[s]);
            else if (ui->cursor_item == 4u) start_edit_text(ui, ui->sess_devname[s], 10u);
        }
    }
}

__attribute__((noinline)) static void render_row_str(const setup_ui_t *ui,
                                                     uint16_t *cells16,
                                                     volatile uint32_t *mmio32,
                                                     int row, int item_idx,
                                                     const char *label,
                                                     const char *val,
                                                     uint8_t val_attr)
{
    uint8_t la = (item_idx >= 0 && ui->cursor_item == (uint8_t)item_idx) ? ATTR_RI_TURQ : ATTR_GREEN;
    put_str(cells16, mmio32, row, 10, la, label);
    if (val) put_str(cells16, mmio32, row, 26, val_attr, val);
}

__attribute__((noinline)) static void render_edit_field(const setup_ui_t *ui,
                                                        uint16_t *cells16,
                                                        volatile uint32_t *mmio32,
                                                        int row, uint8_t item_idx,
                                                        const char *label,
                                                        const char *val,
                                                        uint8_t editable)
{
    if (ui->edit_active && ui->cursor_item == item_idx) {
        render_row_str(ui, cells16, mmio32, row, (int)item_idx, label, ui->edit_buf, ATTR_RI_YELLOW);
        set_cell(cells16, mmio32, row * SETUP_COLS + 26 + ui->edit_len, CELL(ATTR_RI_YELLOW, '_'));
    } else {
        render_row_str(ui, cells16, mmio32, row, (int)item_idx, label, val,
                       editable ? ATTR_YELLOW : ATTR_TURQ);
    }
}

__attribute__((noinline)) static void render_ip_row(const setup_ui_t *ui,
                                                    uint16_t *cells16,
                                                    volatile uint32_t *mmio32,
                                                    int row, uint8_t item_idx,
                                                    const char *label,
                                                    const uint8_t ip[4],
                                                    uint8_t editable)
{
    char buf[20];
    fmt_ip(ip, buf);
    render_edit_field(ui, cells16, mmio32, row, item_idx, label, buf, editable);
}

__attribute__((noinline)) static void render_port_row(const setup_ui_t *ui,
                                                      uint16_t *cells16,
                                                      volatile uint32_t *mmio32,
                                                      int row, uint8_t item_idx,
                                                      const char *label,
                                                      uint16_t port,
                                                      uint8_t show_broker_hint)
{
    char buf[8];
    int p = 0;
    fmt_u16(port, buf, &p);
    buf[p] = '\0';
    render_edit_field(ui, cells16, mmio32, row, item_idx, label, buf, 1u);
    if (show_broker_hint && !(ui->edit_active && ui->cursor_item == item_idx) && port == 5250u) {
        put_str(cells16, mmio32, row, 32, ATTR_WHITE, "(Broker)");
    }
}

static void setup_ui_render_impl(const setup_ui_t *ui,
                                 uint16_t *cells16,
                                 volatile uint32_t *mmio32)
{
    static const char *const main_items[6] = {
        "1. Session Profiles (1-4)",
        "2. Network (IP / DHCP / Transport)",
        "3. SNA / DLSw Controller",
        "4. Display (Palette / Scanline / Debug)",
        "5. Keyboard & EBCDIC Codepage",
        "6. Printer Session (IBM-3812-1 / LPR)"
    };
    static const char *const pal_names[4]   = { "7-COLOR", "GREEN P39", "AMBER", "MONO WHITE" };
    static const char *const vmode_names[4] = { "1440x800@60", "720x400@70", "1280x960@60", "640x480@60" };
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
        render_row_str(ui, cells16, mmio32, 19, -1, "Video Mode  :", vmode_names[ui->video_mode & 3u], ATTR_YELLOW);
        put_str(cells16, mmio32, 19, 39, ATTR_WHITE, "(V=Cycle)");
    } else if (ui->page == SETUP_PAGE_DISPLAY) {
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Display Settings:");
        render_row_str(ui, cells16, mmio32,  6, 0, "Palette     :", pal_names[ui->palette & 3], ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32,  8, 1, "Scanlines   :", ui->scanlines ? "ON" : "OFF", ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32, 10, 2, "Default Grid:", ui->mode_132 ? "28x132" : "25x80", ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32, 12, 3, "Cursor Style:", ui->cursor_blk ? "BLOCK" : "UNDERLINE", ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32, 14, 4, "Keyclick    :", ui->keyclick ? "ON" : "OFF", ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32, 16, 5, "Debug OIA   :", ui->debug_oia ? "ON" : "OFF", ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32, 18, 6, "Video Mode  :", vmode_names[ui->video_mode & 3u], ATTR_YELLOW);
    } else if (ui->page == SETUP_PAGE_KEYBOARD) {
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Keyboard & Codepage Settings:");
        render_row_str(ui, cells16, mmio32, 6, 0, "Keyboard    :", ui->kbd_122 ? "IBM 122-KEY" : "PC 104-KEY", ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32, 8, 1, "Codepage    :", cp_names[ui->codepage_idx % 7], ATTR_YELLOW);
    } else if (ui->page == SETUP_PAGE_NETWORK) {
        const uint8_t *show_ip   = ui->dhcp ? ui->live_ip   : ui->static_ip;
        const uint8_t *show_mask = ui->dhcp ? ui->live_mask : ui->netmask;
        const uint8_t *show_gw   = ui->dhcp ? ui->live_gw   : ui->gateway;
        const uint8_t *show_dns  = ui->dhcp ? ui->live_dns  : ui->dns_ip;
        uint8_t ed = (uint8_t)(!ui->dhcp);
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Network Settings:");
        render_row_str(ui, cells16, mmio32, 6, 0, "IP Mode     :", ui->dhcp ? "DHCP" : "STATIC", ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32, 8, 1, "Transport   :", xport_names[ui->transport & 3], ATTR_YELLOW);
        render_ip_row(ui, cells16, mmio32, 10, 2u, "IP Address  :", show_ip,   ed);
        render_ip_row(ui, cells16, mmio32, 12, 3u, "Netmask     :", show_mask, ed);
        render_ip_row(ui, cells16, mmio32, 14, 4u, "Gateway     :", show_gw,   ed);
        render_ip_row(ui, cells16, mmio32, 16, 5u, "DNS Server  :", show_dns,  ed);
        if (ui->dhcp) {
            put_str(cells16, mmio32, 18, 10, ATTR_WHITE, "(Set IP Mode to STATIC to edit addresses)");
        }
    } else if (ui->page == SETUP_PAGE_SNA_DLSW) {
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "SNA / DLSw Controller Settings:");
        render_row_str(ui, cells16, mmio32, 6, 0, "PU Profile  :",
                       ui->pu_type ? "PU 2.1 (5494 XID3)" : "PU 2.0 (5394 XID0)", ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32, 8, 1, "Max BTU     :",
                       ui->max_btu == 521 ? "521" : (ui->max_btu == 1033 ? "1033" : "2057"), ATTR_YELLOW);
    } else if (ui->page == SETUP_PAGE_PRINTER) {
        put_str(cells16, mmio32, 3, 6, ATTR_TURQ, "Background Printer Session (IBM-3812-1):");
        render_row_str(ui, cells16, mmio32, 5, 0, "Printer Sess:", ui->pr_enabled ? "ENABLED" : "DISABLED", ATTR_YELLOW);
        render_ip_row(ui, cells16, mmio32, 7, 1u, "Host IP     :", ui->pr_host_ip, 1u);
        render_port_row(ui, cells16, mmio32, 9, 2u, "Host Port   :", ui->pr_host_port, 1u);
        render_edit_field(ui, cells16, mmio32, 11, 3u, "Device Name :",
                          ui->pr_devname[0] ? ui->pr_devname : "(auto)", 1u);
        render_row_str(ui, cells16, mmio32, 13, 4, "Output Mode :",
                       ui->print_mode ? "RAW TCP (9100)" : "LPR RFC1179 (515)", ATTR_YELLOW);
        render_ip_row(ui, cells16, mmio32, 15, 5u, "Printer IP  :", ui->pr_ip, 1u);
        render_port_row(ui, cells16, mmio32, 17, 6u, "Printer Port:", ui->pr_port, 0u);
        render_edit_field(ui, cells16, mmio32, 19, 7u, "LPR Queue   :",
                          ui->pr_queue[0] ? ui->pr_queue : "lp", (uint8_t)(!ui->print_mode));
    } else {
        uint8_t s = (uint8_t)(ui->active_sess & 3u);
        char snum[2] = { (char)('1' + s), '\0' };
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Display Session Profiles (1-4):");
        render_row_str(ui, cells16, mmio32, 6, 0, "Session Slot:", snum, ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32, 8, 1, "Enabled     :", ui->sess_enabled[s] ? "YES" : "NO", ATTR_YELLOW);
        render_ip_row(ui, cells16, mmio32, 10, 2u, "Host IP     :", ui->sess_host_ip[s], 1u);
        render_port_row(ui, cells16, mmio32, 12, 3u, "Host Port   :", ui->sess_host_port[s], 1u);
        render_edit_field(ui, cells16, mmio32, 14, 4u, "Device Name :",
                          ui->sess_devname[s][0] ? ui->sess_devname[s] : "(auto)", 1u);
        render_row_str(ui, cells16, mmio32, 16, 5, "Model       :",
                       ui->sess_mode_132[s] ? "IBM-3477-FC (27x132)" : "IBM-3179-2 (24x80)", ATTR_YELLOW);
        render_row_str(ui, cells16, mmio32, 18, -1, "Provisioning:",
                       ui->broker_active ? NULL : "FLASH / STATIC", ATTR_WHITE);
        if (ui->broker_active) {
            char bp[20];
            int bpos, pp = 0;
            fmt_ip(ui->broker_ip, bp);
            put_str(cells16, mmio32, 18, 26, ATTR_GREEN, "PANOS38 ");
            put_str(cells16, mmio32, 18, 34, ATTR_GREEN, bp);
            bpos = (int)strlen(bp);
            set_cell(cells16, mmio32, 18 * SETUP_COLS + 34 + bpos, CELL(ATTR_GREEN, ':'));
            fmt_u16(ui->broker_port, pbuf, &pp);
            pbuf[pp] = '\0';
            put_str(cells16, mmio32, 18, 35 + bpos, ATTR_GREEN, pbuf);
        }
    }

    if (ui->edit_active) {
        put_str(cells16, mmio32, 21, 6, ATTR_WHITE, is_text_edit_field(ui) ? "Chars" : "Num/.");
        put_str(cells16, mmio32, 21, 12, ATTR_WHITE, "Bksp=Del Enter=Accept Esc=Cancel");
    } else {
        put_str(cells16, mmio32, 21, 6, ATTR_WHITE, "Up/Down=Move  Enter/Left/Right=Change  F10=Save  F3/Esc=Back");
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
