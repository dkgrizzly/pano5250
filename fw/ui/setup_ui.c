/* SPDX-License-Identifier: MIT */
/* Pano5250 — IBM 3488-style text Setup Mode menu renderer */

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

/* Font ROM box-drawing indices */
#define GLYPH_HLINE    0x80u
#define GLYPH_VLINE    0x81u
#define GLYPH_TL       0x82u
#define GLYPH_TR       0x83u
#define GLYPH_BL       0x84u
#define GLYPH_BR       0x85u
#define GLYPH_DHLINE   0x8Bu
#define GLYPH_DTL      0x8Du
#define GLYPH_DTR      0x8Eu
#define GLYPH_DBL      0x8Fu
#define GLYPH_DBR      0x90u
#define GLYPH_DVERT    0x8Cu
#define GLYPH_OIA_OK   0xA0u

static inline void set_cell(uint16_t *cells16, volatile uint32_t *mmio32, int idx, uint16_t val)
{
    if (cells16) cells16[idx] = val;
    if (mmio32)  mmio32[idx]  = (uint32_t)val;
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
    ui->page         = SETUP_PAGE_MAIN;
    ui->cursor_item  = 0;
    ui->dirty        = 1;
    ui->save_req     = 0;
    ui->exit_req     = 0;
    ui->palette      = 0;
    ui->scanlines    = 0;
    ui->mode_132     = 0;
    ui->cursor_blk   = 0;
    ui->keyclick     = 1;
    ui->kbd_122      = 0;
    ui->codepage_idx = 0;
    ui->dhcp         = 1;
    ui->transport    = 0;
    ui->pu_type      = 1;
    ui->sap          = 0x04;
    ui->max_btu      = 1033;
    ui->print_mode   = 0;
    ui->active_sess  = 0;
}

static uint8_t page_item_count(setup_page_t page)
{
    switch (page) {
        case SETUP_PAGE_MAIN:     return 6;
        case SETUP_PAGE_SESSIONS: return 2;
        case SETUP_PAGE_NETWORK:  return 2;
        case SETUP_PAGE_SNA_DLSW: return 2;
        case SETUP_PAGE_DISPLAY:  return 5;
        case SETUP_PAGE_KEYBOARD: return 2;
        case SETUP_PAGE_PRINTER:  return 1;
        default:                  return 1;
    }
}

void setup_ui_handle_key(setup_ui_t *ui, setup_key_t key)
{
    uint8_t n = page_item_count(ui->page);
    ui->dirty = 1;

    switch (key) {
        case SETUP_KEY_UP:
            ui->cursor_item = (ui->cursor_item == 0) ? (uint8_t)(n - 1) : (uint8_t)(ui->cursor_item - 1);
            return;
        case SETUP_KEY_DOWN:
            ui->cursor_item = (uint8_t)((ui->cursor_item + 1) % n);
            return;
        case SETUP_KEY_ESC:
            if (ui->page != SETUP_PAGE_MAIN) {
                ui->page = SETUP_PAGE_MAIN;
                ui->cursor_item = 0;
            } else {
                ui->exit_req = 1;
            }
            return;
        case SETUP_KEY_F3_EXIT:
            ui->exit_req = 1;
            return;
        case SETUP_KEY_F10_SAVE:
            ui->save_req = 1;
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
            ui->cursor_item = 0;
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
            default: break;
        }
    } else if (ui->page == SETUP_PAGE_KEYBOARD) {
        if (ui->cursor_item == 0) ui->kbd_122 = (uint8_t)(ui->kbd_122 ^ 1);
        else ui->codepage_idx = (uint8_t)((ui->codepage_idx + (key == SETUP_KEY_LEFT ? 6 : 1)) % 7);
    } else if (ui->page == SETUP_PAGE_NETWORK) {
        if (ui->cursor_item == 0) ui->dhcp = (uint8_t)(ui->dhcp ^ 1);
        else ui->transport = (uint8_t)((ui->transport + (key == SETUP_KEY_LEFT ? 3 : 1)) & 3);
    } else if (ui->page == SETUP_PAGE_SNA_DLSW) {
        if (ui->cursor_item == 0) {
            ui->pu_type = (uint8_t)(ui->pu_type ^ 1);
        } else {
            if (ui->max_btu == 521) ui->max_btu = 1033;
            else if (ui->max_btu == 1033) ui->max_btu = 2057;
            else ui->max_btu = 521;
        }
    } else if (ui->page == SETUP_PAGE_PRINTER) {
        ui->print_mode = (uint8_t)(ui->print_mode ^ 1);
    } else if (ui->page == SETUP_PAGE_SESSIONS) {
        if (ui->cursor_item == 0) ui->active_sess = (uint8_t)((ui->active_sess + 1) & 7);
        else ui->transport = (uint8_t)((ui->transport + 1) & 3);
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
        "4. Display (Palette / Scanline / 132)",
        "5. Keyboard & EBCDIC Codepage",
        "6. Printer Output (LPR / TCP 9100)"
    };
    static const char *const pal_names[4] = { "7-COLOR", "GREEN P39", "AMBER", "MONO WHITE" };
    static const char *const cp_names[7]  = { "CP037", "CP1140", "CP500", "CP285", "CP273", "CP297", "CP1148" };
    static const char *const xport_names[4] = { "TN5250E", "TN5250S", "DLSW", "RAW LLC2" };
    int i;

    for (i = 0; i < SETUP_ROWS * SETUP_COLS; i++) {
        set_cell(cells16, mmio32, i, CELL(ATTR_GREEN, ' '));
    }

    draw_box(cells16, mmio32, 1, 2, 22, 77, ATTR_BLUE);
    put_str(cells16, mmio32, 1, 22, ATTR_RI_WHITE, " IBM 3488 / PANO5250 SETUP MODE ");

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
    } else if (ui->page == SETUP_PAGE_KEYBOARD) {
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Keyboard & Codepage Settings:");
        put_str(cells16, mmio32, 6, 10, ui->cursor_item == 0 ? ATTR_RI_TURQ : ATTR_GREEN, "Keyboard    :");
        put_str(cells16, mmio32, 6, 26, ATTR_YELLOW, ui->kbd_122 ? "IBM 122-KEY" : "PC 104-KEY");
        put_str(cells16, mmio32, 8, 10, ui->cursor_item == 1 ? ATTR_RI_TURQ : ATTR_GREEN, "Codepage    :");
        put_str(cells16, mmio32, 8, 26, ATTR_YELLOW, cp_names[ui->codepage_idx % 7]);
    } else if (ui->page == SETUP_PAGE_NETWORK) {
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Network Settings:");
        put_str(cells16, mmio32, 6, 10, ui->cursor_item == 0 ? ATTR_RI_TURQ : ATTR_GREEN, "IP Mode     :");
        put_str(cells16, mmio32, 6, 26, ATTR_YELLOW, ui->dhcp ? "DHCP" : "STATIC");
        put_str(cells16, mmio32, 8, 10, ui->cursor_item == 1 ? ATTR_RI_TURQ : ATTR_GREEN, "Transport   :");
        put_str(cells16, mmio32, 8, 26, ATTR_YELLOW, xport_names[ui->transport & 3]);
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
        put_str(cells16, mmio32, 4, 6, ATTR_TURQ, "Session Profiles:");
        put_str(cells16, mmio32, 6, 10, ui->cursor_item == 0 ? ATTR_RI_TURQ : ATTR_GREEN, "Active Sess :");
        set_cell(cells16, mmio32, 6 * SETUP_COLS + 26, CELL(ATTR_YELLOW, (char)('1' + (ui->active_sess & 7))));
        put_str(cells16, mmio32, 8, 10, ui->cursor_item == 1 ? ATTR_RI_TURQ : ATTR_GREEN, "Transport   :");
        put_str(cells16, mmio32, 8, 26, ATTR_YELLOW, xport_names[ui->transport & 3]);
    }

    put_str(cells16, mmio32, 20, 6, ATTR_WHITE, "Up/Down=Move  Enter/Left/Right=Change  F10=Save  F3/Esc=Back");

    /* OIA row 24 */
    set_cell(cells16, mmio32, 24 * SETUP_COLS + 1, CELL(ATTR_WHITE, GLYPH_OIA_OK));
    put_str(cells16, mmio32, 24, 3, ATTR_WHITE, "SETUP  PTCF READY");
}

void setup_ui_render(const setup_ui_t *ui, uint16_t cells[SETUP_ROWS * SETUP_COLS])
{
    setup_ui_render_impl(ui, cells, 0);
}

void setup_ui_render_mmio(const setup_ui_t *ui, volatile uint32_t *mmio_cells)
{
    setup_ui_render_impl(ui, 0, mmio_cells);
}
