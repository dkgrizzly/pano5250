/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room IBM 5250 Data Stream Engine and ENPTUI renderer */

#include "pano5250_mem.h"
#include "pano5250_ds5250.h"

/* M0 RTL cell attribute bits */
#define R_COLOR_GREEN  0x00u
#define R_COLOR_WHITE  0x01u
#define R_COLOR_RED    0x02u
#define R_COLOR_TURQ   0x03u
#define R_COLOR_YELLOW 0x04u
#define R_COLOR_PINK   0x05u
#define R_COLOR_BLUE   0x06u
#define R_RI           0x08u
#define R_UL           0x10u
#define R_BL           0x20u
#define R_CS           0x40u
#define R_ND           0x80u

/* 5250 Escape + Commands */
#define CMD_CLEAR_UNIT     0x40u
#define CMD_CLEAR_UNIT_ALT 0x20u
#define CMD_CLEAR_FMT      0x50u
#define CMD_WTD            0x11u
#define CMD_WRITE_ERR      0x21u
#define CMD_SAVE_SCR       0x02u
#define CMD_RESTORE_SCR    0x12u
#define CMD_ROLL           0x23u
#define CMD_READ_INPUT     0x42u
#define CMD_READ_MDT       0x52u
#define CMD_READ_SCREEN    0x62u
#define CMD_READ_IMMED     0x72u
#define CMD_WSF            0xF3u

/* 5250 Orders */
#define ORD_SF   0x1Du
#define ORD_SBA  0x11u
#define ORD_IC   0x13u
#define ORD_MC   0x14u
#define ORD_RA   0x02u
#define ORD_EA   0x12u
#define ORD_TD   0x10u
#define ORD_WDSF 0x15u
#define ORD_WEA  0x28u

/* Font ROM box-drawing indices */
#define G_HLINE 0x80u
#define G_VLINE 0x81u
#define G_TL    0x82u
#define G_TR    0x83u
#define G_BL    0x84u
#define G_BR    0x85u
#define G_OIA   0xA0u
#define G_INH   0xA1u
#define G_INS   0xA2u
#define G_MSG   0xA4u

__attribute__((noinline)) static uint8_t decode_5250_attr(uint8_t sa)
{
    static const uint8_t attr_lut[32] = {
        R_COLOR_GREEN,                      /* 0x20 */
        R_COLOR_GREEN | R_RI,               /* 0x21 */
        R_COLOR_WHITE,                      /* 0x22 */
        R_COLOR_WHITE | R_RI,               /* 0x23 */
        R_COLOR_GREEN | R_UL,               /* 0x24 */
        R_COLOR_GREEN | R_UL | R_RI,        /* 0x25 */
        R_COLOR_WHITE | R_UL,               /* 0x26 */
        R_ND,                               /* 0x27 */
        R_COLOR_RED,                        /* 0x28 */
        R_COLOR_RED | R_RI,                 /* 0x29 */
        R_COLOR_RED | R_BL,                 /* 0x2A */
        R_COLOR_RED | R_RI | R_BL,          /* 0x2B */
        R_COLOR_RED | R_UL,                 /* 0x2C */
        R_COLOR_RED | R_UL | R_RI,          /* 0x2D */
        R_COLOR_RED | R_UL | R_BL,          /* 0x2E */
        R_ND,                               /* 0x2F */
        R_COLOR_TURQ | R_CS,                /* 0x30 */
        R_COLOR_TURQ | R_CS | R_RI,         /* 0x31 */
        R_COLOR_YELLOW | R_CS,              /* 0x32 */
        R_COLOR_YELLOW | R_CS | R_RI,       /* 0x33 */
        R_COLOR_TURQ | R_UL | R_CS,         /* 0x34 */
        R_COLOR_TURQ | R_UL | R_RI | R_CS,  /* 0x35 */
        R_COLOR_YELLOW | R_UL | R_CS,       /* 0x36 */
        R_ND,                               /* 0x37 */
        R_COLOR_PINK,                       /* 0x38 */
        R_COLOR_PINK | R_RI,                /* 0x39 */
        R_COLOR_BLUE,                       /* 0x3A */
        R_COLOR_BLUE | R_RI,                /* 0x3B */
        R_COLOR_PINK | R_UL,                /* 0x3C */
        R_COLOR_PINK | R_UL | R_RI,         /* 0x3D */
        R_COLOR_BLUE | R_UL,                /* 0x3E */
        R_ND                                /* 0x3F */
    };
    if (sa >= 0x20u && sa <= 0x3Fu) return attr_lut[sa - 0x20u];
    return R_COLOR_GREEN;
}

static void build_query_reply(ds5250_t *ds)
{
    uint8_t *q = ds->query_reply;
    const char *mstr = "3488";
    memset(q, 0, sizeof(ds->query_reply));
    /* Row 0, Col 0, AID 0x88 (Query Reply) */
    q[0] = 0x00u; q[1] = 0x00u; q[2] = 0x88u;
    /* Structured field length (58 bytes), Class 0xD9, Type 0x70, Flags 0x80 */
    q[3] = 0x00u; q[4] = 0x3Au;
    q[5] = 0xD9u; q[6] = 0x70u; q[7] = 0x80u;
    q[8] = 0x06u; q[9] = 0x00u; /* Workstation control unit */
    /* Software level */
    q[10] = 0x01u; q[11] = 0x01u; q[12] = 0x00u;
    /* Model ID in EBCDIC (4 bytes) */
    if (ds->model == DS_MODEL_5251_11)      mstr = "5251";
    else if (ds->model == DS_MODEL_3179_2)  mstr = "3179";
    else if (ds->model == DS_MODEL_3477_FC) mstr = "3477";
    q[23] = pano5250_glyph_to_ebcdic(ds->codepage, (uint8_t)mstr[0]);
    q[24] = pano5250_glyph_to_ebcdic(ds->codepage, (uint8_t)mstr[1]);
    q[25] = pano5250_glyph_to_ebcdic(ds->codepage, (uint8_t)mstr[2]);
    q[26] = pano5250_glyph_to_ebcdic(ds->codepage, (uint8_t)mstr[3]);
    /* Color + 27x132 + ENPTUI capabilities bitmask */
    q[31] = (ds->model == DS_MODEL_5251_11) ? 0x00u : 0x01u; /* Color capable */
    q[32] = 0x01u; /* Extended display / ENPTUI */
    q[33] = 0x07u; /* Window + scrollbar + pushbutton */
    ds->query_reply_len = 61u;
}

void ds5250_clear_unit(ds5250_t *ds, uint8_t is_132)
{
    uint16_t i;
#if (DS5250_MAX_ROWS >= 27) && (DS5250_MAX_COLS >= 132)
    ds->mode_132    = is_132 ? 1u : 0u;
    ds->rows        = is_132 ? 27u : 24u;
    ds->cols        = is_132 ? 132u : 80u;
#else
    (void)is_132;
    ds->mode_132    = 0u;
    ds->rows        = 24u;
    ds->cols        = 80u;
#endif
    ds->cur_row          = 0u;
    ds->cur_col          = 0u;
    ds->ic_row           = 0u;
    ds->ic_col           = 0u;
    ds->need_default_cur = 1u;
    ds->field_count      = 0u;
    ds->btn_count   = 0u;
    ds->win_active  = 0u;
    ds->err_active  = 0u;
    for (i = 0; i < DS5250_MAX_CELLS; i++) {
        ds->ebcdic[i] = 0x40u;
        ds->attr[i]   = R_COLOR_GREEN;
    }
}

void ds5250_init(ds5250_t *ds, ds5250_model_t model, pano5250_cp_t cp)
{
    memset(ds, 0, sizeof(*ds));
    ds->model    = model;
    ds->codepage = cp;
    memcpy(ds->oia_label, "TN5250E", 7);
    ds5250_clear_unit(ds, 0u);
    build_query_reply(ds);
}

static uint16_t parse_wtd(ds5250_t *ds, const uint8_t *buf, uint16_t len, uint16_t pos)
{
    uint8_t cur_attr = R_COLOR_GREEN;
    uint16_t total = (uint16_t)(ds->rows * ds->cols);
    uint16_t p = (uint16_t)(ds->cur_row * ds->cols + ds->cur_col);
    ds5250_field_t *open_field = NULL;

#define CLOSE_OPEN_FIELD() \
    do { \
        if (open_field) { \
            open_field->length = (p > open_field->start_pos) \
                                 ? (uint16_t)(p - open_field->start_pos) : 0u; \
            open_field = NULL; \
        } \
    } while (0)

    if (pos + 2u <= len) {
        uint8_t cc1 = buf[pos++];
        uint8_t cc2 = buf[pos++];
        uint8_t kbd_op = (uint8_t)(cc1 & 0xE0u);
        if (kbd_op != 0u) {
            ds->kbd_locked = 1u;
            if (kbd_op == 0x40u || kbd_op == 0x60u) {
                uint16_t fi;
                for (fi = 0u; fi < ds->field_count; fi++) {
                    if (kbd_op == 0x60u || !ds->fields[fi].bypass) {
                        ds->fields[fi].mdt = 0u;
                    }
                }
            }
        }
        if (cc2 & 0x08u) ds->msg_wait = 1u;
        if (cc2 & 0x10u) ds->msg_wait = 0u;
        if (cc2 & 0x04u) ds->bell_pending = 1u;
        if (cc2 & 0x02u) ds->kbd_locked = 0u;
    }

    while (pos < len) {
        uint8_t b = buf[pos++];
        if (b == 0x04u) {
            CLOSE_OPEN_FIELD();
            return (uint16_t)(pos - 1u); /* chained 5250 ESC command */
        } else if (b == ORD_SBA && pos + 2u <= len) {
            uint8_t r = buf[pos++];
            uint8_t c = buf[pos++];
            CLOSE_OPEN_FIELD();
            if (r >= 1u && r <= ds->rows && c >= 1u && c <= ds->cols) {
                p = (uint16_t)((r - 1u) * ds->cols + (c - 1u));
            }
        } else if (b == ORD_IC && pos + 2u <= len) {
            uint8_t r = buf[pos++];
            uint8_t c = buf[pos++];
            CLOSE_OPEN_FIELD();
            if (r >= 1u && r <= ds->rows && c >= 1u && c <= ds->cols) {
                ds->ic_row           = (uint8_t)(r - 1u);
                ds->ic_col           = (uint8_t)(c - 1u);
                ds->cur_row          = ds->ic_row;
                ds->cur_col          = ds->ic_col;
                ds->need_default_cur = 0u;
            }
        } else if (b == ORD_MC && pos + 2u <= len) {
            uint8_t r = buf[pos++];
            uint8_t c = buf[pos++];
            CLOSE_OPEN_FIELD();
            if (r >= 1u && r <= ds->rows && c >= 1u && c <= ds->cols) {
                ds->cur_row          = (uint8_t)(r - 1u);
                ds->cur_col          = (uint8_t)(c - 1u);
                ds->need_default_cur = 0u;
            }
        } else if (b == ORD_RA && pos + 3u <= len) {
            uint8_t tr = buf[pos++];
            uint8_t tc = buf[pos++];
            uint8_t ch = buf[pos++];
            uint16_t end_p = (uint16_t)((tr >= 1u ? tr - 1u : 0u) * ds->cols + (tc >= 1u ? tc - 1u : 0u));
            CLOSE_OPEN_FIELD();
            if (end_p >= total) end_p = (uint16_t)(total - 1u);
            while (p <= end_p && p < total) {
                ds->ebcdic[p] = ch;
                ds->attr[p]   = cur_attr;
                p++;
            }
        } else if (b == ORD_EA && pos + 2u <= len) {
            uint8_t tr = buf[pos++];
            uint8_t tc = buf[pos++];
            uint16_t end_p = (uint16_t)((tr >= 1u ? tr - 1u : 0u) * ds->cols + (tc >= 1u ? tc - 1u : 0u));
            CLOSE_OPEN_FIELD();
            if (end_p >= total) end_p = (uint16_t)(total - 1u);
            while (p <= end_p && p < total) {
                ds->ebcdic[p] = 0x40u;
                ds->attr[p]   = R_COLOR_GREEN;
                p++;
            }
        } else if (b == ORD_SF && pos + 1u <= len) {
            uint16_t ffw = 0u;
            uint16_t fcw = 0u;
            uint8_t sa = buf[pos];
            uint16_t flen = 0u;
            CLOSE_OPEN_FIELD();
            if (sa >= 0x40u && sa <= 0x7Fu && pos + 3u <= len) {
                ffw = (uint16_t)(((uint16_t)buf[pos] << 8) | buf[pos + 1]);
                pos += 2u;
                while (pos + 2u <= len && (buf[pos] & 0x80u) != 0u) {
                    fcw = (uint16_t)(((uint16_t)buf[pos] << 8) | buf[pos + 1]);
                    pos += 2u;
                }
            } else if (sa == 0x00u && pos + 3u <= len && buf[pos + 1u] == 0x00u &&
                       buf[pos + 2u] >= 0x20u && buf[pos + 2u] <= 0x3Fu) {
                pos += 2u;
            }
            if (pos >= len) break;
            sa = buf[pos++];
            cur_attr = decode_5250_attr(sa);
            if (p < total) {
                ds->ebcdic[p] = 0x40u;
                ds->attr[p]   = R_COLOR_GREEN;
                p++;
            }
            if (pos + 2u <= len && buf[pos] <= 0x0Fu) {
                uint16_t cand = (uint16_t)(((uint16_t)buf[pos] << 8) | buf[pos + 1]);
                if (cand >= 1u && cand <= total) {
                    pos += 2u;
                    flen = cand;
                }
            }
            if (ds->field_count < DS5250_MAX_FIELDS) {
                ds5250_field_t *f = &ds->fields[ds->field_count++];
                f->start_pos = p;
                f->length    = flen;
                f->ffw       = ffw;
                f->fcw       = fcw;
                f->mdt       = (uint8_t)((ffw & 0x0800u) != 0u);
                f->bypass    = (uint8_t)((ffw == 0u) || ((ffw & 0x2000u) != 0u));
                f->non_disp  = (uint8_t)((cur_attr & R_ND) != 0u);
                if (flen == 0u) {
                    open_field = f;
                }
            }
            /* Paint field attribute across its span when explicit length was given */
            if (flen > 0u) {
                uint16_t k;
                for (k = 0; k < flen && (uint16_t)(p + k) < total; k++) {
                    ds->attr[p + k] = cur_attr;
                }
            }
        } else if (b == ORD_WDSF && pos + 2u <= len) {
            /* Simplified ENPTUI structured field:
             * [len_hi][len_lo][type=0x01 window / 0x02 button]... */
            uint16_t sf_len = (uint16_t)(((uint16_t)buf[pos] << 8) | buf[pos + 1]);
            uint16_t sf_end = (uint16_t)(pos + sf_len);
            CLOSE_OPEN_FIELD();
            if (sf_len >= 6u && sf_end <= len) {
                uint8_t sf_type = buf[pos + 2u];
                if (sf_type == 0x01u) {
                    ds->win_active = 1u;
                    ds->win_r0 = buf[pos + 3u];
                    ds->win_c0 = buf[pos + 4u];
                    ds->win_r1 = buf[pos + 5u];
                    ds->win_c1 = (sf_len >= 7u) ? buf[pos + 6u] : (uint8_t)(ds->win_c0 + 20u);
                } else if (sf_type == 0x02u && ds->btn_count < DS5250_MAX_BTNS) {
                    ds5250_btn_t *bt = &ds->buttons[ds->btn_count++];
                    uint8_t llen = (uint8_t)(sf_len > 7u ? sf_len - 7u : 0u);
                    if (llen > 15u) llen = 15u;
                    bt->active    = 1u;
                    bt->row       = buf[pos + 3u];
                    bt->col_start = buf[pos + 4u];
                    bt->col_end   = buf[pos + 5u];
                    bt->aid       = buf[pos + 6u];
                    memset(bt->label, 0, sizeof(bt->label));
                    if (llen > 0u) memcpy(bt->label, buf + pos + 7u, llen);
                }
            }
            pos = (sf_end <= len && sf_len >= 2u) ? sf_end : len;
        } else if (b == ORD_TD && pos + 2u <= len) {
            pos += 2u; /* Transparent data length skip */
        } else if (b == ORD_WEA && pos + 2u <= len) {
            pos += 2u;
        } else if (b >= 0x20u && b <= 0x3Fu) {
            CLOSE_OPEN_FIELD();
            cur_attr = decode_5250_attr(b);
            if (p < total) {
                ds->attr[p] = cur_attr;
                p++;
            }
        } else {
            if (p < total) {
                ds->ebcdic[p] = b;
                ds->attr[p]   = cur_attr;
                p++;
            }
        }
    }
    CLOSE_OPEN_FIELD();
#undef CLOSE_OPEN_FIELD
    return len;
}

static void apply_default_cursor(ds5250_t *ds)
{
    uint16_t i;
    if (!ds->need_default_cur || ds->field_count == 0u) return;
    for (i = 0u; i < ds->field_count; i++) {
        const ds5250_field_t *f = &ds->fields[i];
        if (!f->bypass && f->length > 0u) {
            ds->ic_row           = (uint8_t)(f->start_pos / ds->cols);
            ds->ic_col           = (uint8_t)(f->start_pos % ds->cols);
            ds->cur_row          = ds->ic_row;
            ds->cur_col          = ds->ic_col;
            ds->need_default_cur = 0u;
            return;
        }
    }
}

static void move_field_next(ds5250_t *ds, uint16_t cur_pos)
{
    uint16_t i;
    int first = -1;
    for (i = 0u; i < ds->field_count; i++) {
        const ds5250_field_t *f = &ds->fields[i];
        if (f->bypass || f->length == 0u) continue;
        if (first < 0) first = (int)i;
        if (f->start_pos > cur_pos) {
            ds->cur_row = (uint8_t)(f->start_pos / ds->cols);
            ds->cur_col = (uint8_t)(f->start_pos % ds->cols);
            return;
        }
    }
    if (first >= 0) {
        ds->cur_row = (uint8_t)(ds->fields[first].start_pos / ds->cols);
        ds->cur_col = (uint8_t)(ds->fields[first].start_pos % ds->cols);
    }
}

static void move_field_prev(ds5250_t *ds, uint16_t cur_pos)
{
    int i;
    int last = -1;
    for (i = (int)ds->field_count - 1; i >= 0; i--) {
        const ds5250_field_t *f = &ds->fields[i];
        if (f->bypass || f->length == 0u) continue;
        if (last < 0) last = i;
        if (f->start_pos < cur_pos) {
            ds->cur_row = (uint8_t)(f->start_pos / ds->cols);
            ds->cur_col = (uint8_t)(f->start_pos % ds->cols);
            return;
        }
    }
    if (last >= 0) {
        ds->cur_row = (uint8_t)(ds->fields[last].start_pos / ds->cols);
        ds->cur_col = (uint8_t)(ds->fields[last].start_pos % ds->cols);
    }
}

int ds5250_process(ds5250_t *ds, const uint8_t *buf, uint16_t len)
{
    uint16_t pos = 0u;
    uint8_t cmd;
    int ret = 0;
    if (len == 0u) return 0;

    while (pos < len) {
        if (buf[pos] == 0x04u) {
            pos++;
            if (pos >= len) break;
        }
        cmd = buf[pos++];
        switch (cmd) {
            case CMD_CLEAR_UNIT:
                ds5250_clear_unit(ds, 0u);
                break;
            case CMD_CLEAR_UNIT_ALT:
                ds5250_clear_unit(ds, 1u);
                break;
            case CMD_CLEAR_FMT:
                ds->field_count      = 0u;
                ds->need_default_cur = 1u;
                break;
            case CMD_WTD:
                pos = parse_wtd(ds, buf, len, pos);
                break;
            case CMD_WRITE_ERR: {
                uint8_t i = 0u;
                ds->err_active = 1u;
                ds->kbd_locked = 1u;
                ds->bell_pending = 1u;
                memset(ds->err_line, 0x40u, sizeof(ds->err_line));
                while (pos < len && buf[pos] != 0x04u && i < 80u) ds->err_line[i++] = buf[pos++];
                break;
            }
            case CMD_ROLL:
                if (pos + 2u <= len) pos = (uint16_t)(pos + 2u);
                else pos = len;
                break;
            case CMD_SAVE_SCR:
#ifndef DS5250_NO_SAVE_BUF
                memcpy(ds->saved_ebcdic, ds->ebcdic, sizeof(ds->ebcdic));
                memcpy(ds->saved_attr, ds->attr, sizeof(ds->attr));
                ds->has_saved = 1u;
#endif
                break;
            case CMD_RESTORE_SCR:
#ifndef DS5250_NO_SAVE_BUF
                if (ds->has_saved) {
                    memcpy(ds->ebcdic, ds->saved_ebcdic, sizeof(ds->ebcdic));
                    memcpy(ds->attr, ds->saved_attr, sizeof(ds->attr));
                }
#endif
                break;
            case CMD_WSF: {
                uint16_t sf_len = (pos + 2u <= len)
                    ? (uint16_t)(((uint16_t)buf[pos] << 8) | buf[pos + 1u]) : 0u;
                if (pos + 2u == len || (pos + 4u <= len && buf[pos + 2u] == 0xD9u && buf[pos + 3u] == 0x70u)) {
                    build_query_reply(ds);
                    ret = 1;
                }
                pos = (sf_len >= 2u && (uint32_t)pos + sf_len <= len) ? (uint16_t)(pos + sf_len) : len;
                break;
            }
            case CMD_READ_INPUT:
            case CMD_READ_MDT:
            case CMD_READ_SCREEN:
            case CMD_READ_IMMED:
                ds->kbd_locked = 0u;
                if (pos + 2u <= len && buf[pos] != 0x04u) pos = (uint16_t)(pos + 2u);
                break;
            default:
                pos = len;
                break;
        }
    }
    apply_default_cursor(ds);
    return ret;
}

static ds5250_field_t *find_field_at(ds5250_t *ds, uint16_t pos)
{
    uint16_t i;
    for (i = 0; i < ds->field_count; i++) {
        ds5250_field_t *f = &ds->fields[i];
        if (!f->bypass && pos >= f->start_pos && pos < (uint16_t)(f->start_pos + f->length)) {
            return f;
        }
    }
    return NULL;
}

uint16_t ds5250_build_mdt_reply(const ds5250_t *ds, uint8_t aid,
                                uint8_t *out, uint16_t max_len)
{
    uint16_t n = 0u;
    uint16_t i;
    if (max_len < 3u) return 0u;
    out[n++] = (uint8_t)(ds->cur_row + 1u);
    out[n++] = (uint8_t)(ds->cur_col + 1u);
    out[n++] = aid;

    for (i = 0; i < ds->field_count; i++) {
        const ds5250_field_t *f = &ds->fields[i];
        uint16_t k;
        uint8_t r, c;
        if (!f->mdt) continue;
        if ((uint32_t)n + 3u + f->length > max_len) break;
        r = (uint8_t)((f->start_pos / ds->cols) + 1u);
        c = (uint8_t)((f->start_pos % ds->cols) + 1u);
        out[n++] = ORD_SBA;
        out[n++] = r;
        out[n++] = c;
        for (k = 0; k < f->length; k++) {
            out[n++] = ds->ebcdic[f->start_pos + k];
        }
    }
    return n;
}

int ds5250_handle_key(ds5250_t *ds, pano5250_key_event_t ev,
                      uint8_t *reply_out, uint16_t reply_max)
{
    uint16_t pos = (uint16_t)(ds->cur_row * ds->cols + ds->cur_col);
    if (ev.kind == KEY_ACT_RESET) {
        ds->kbd_locked = 0u;
        ds->err_active = 0u;
        return 0;
    }
    if (ds->kbd_locked) return 0;

    switch (ev.kind) {
        case KEY_ACT_CHAR: {
            ds5250_field_t *f = find_field_at(ds, pos);
            if (f) {
                uint8_t ch = ev.value;
                if ((f->ffw & 0x0020u) != 0u && ch >= 'a' && ch <= 'z') {
                    ch = (uint8_t)(ch - 32u);
                }
                ds->ebcdic[pos] = pano5250_glyph_to_ebcdic(ds->codepage, ch);
                f->mdt = 1u;
                if (pos + 1u < (uint16_t)(f->start_pos + f->length)) {
                    pos++;
                    ds->cur_row = (uint8_t)(pos / ds->cols);
                    ds->cur_col = (uint8_t)(pos % ds->cols);
                }
            }
            return 0;
        }
        case KEY_ACT_FIELD_EXIT:
        case KEY_ACT_FIELD_PLUS:
        case KEY_ACT_FIELD_MINUS: {
            ds5250_field_t *f = find_field_at(ds, pos);
            if (f) {
                uint16_t end_p = (uint16_t)(f->start_pos + f->length);
                uint16_t k;
                for (k = pos; k < end_p; k++) ds->ebcdic[k] = 0x00u;
                f->mdt = 1u;
                move_field_next(ds, f->start_pos);
            }
            return 0;
        }
        case KEY_ACT_DELETE: {
            ds5250_field_t *f = find_field_at(ds, pos);
            if (f) {
                uint16_t end_p = (uint16_t)(f->start_pos + f->length);
                uint16_t k;
                for (k = pos; k + 1u < end_p; k++) {
                    ds->ebcdic[k] = ds->ebcdic[k + 1u];
                }
                if (end_p > f->start_pos) ds->ebcdic[end_p - 1u] = 0x00u;
                f->mdt = 1u;
            }
            return 0;
        }
        case KEY_ACT_BACKSPACE:
            if (ds->cur_col > 0u) ds->cur_col--;
            return 0;
        case KEY_ACT_TAB:
            move_field_next(ds, pos);
            return 0;
        case KEY_ACT_BACKTAB:
            move_field_prev(ds, pos);
            return 0;
        case KEY_ACT_INSERT:
            ds->insert_mode ^= 1u;
            return 0;
        case KEY_ACT_UP:    if (ds->cur_row > 0u) ds->cur_row--; return 0;
        case KEY_ACT_DOWN:  if (ds->cur_row + 1u < ds->rows) ds->cur_row++; return 0;
        case KEY_ACT_LEFT:  if (ds->cur_col > 0u) ds->cur_col--; return 0;
        case KEY_ACT_RIGHT: if (ds->cur_col + 1u < ds->cols) ds->cur_col++; return 0;
        case KEY_ACT_HOME:  ds->cur_row = ds->ic_row; ds->cur_col = ds->ic_col; return 0;
        case KEY_ACT_AID:
            if (reply_out && reply_max >= 3u) {
                ds->kbd_locked = 1u;
                return (int)ds5250_build_mdt_reply(ds, ev.value, reply_out, reply_max);
            }
            return 0;
        default:
            return 0;
    }
}

int ds5250_handle_mouse_click(ds5250_t *ds, uint8_t row, uint8_t col,
                              uint8_t *reply_out, uint16_t reply_max)
{
    uint8_t i;
    if (row < ds->rows && col < ds->cols) {
        ds->cur_row = row;
        ds->cur_col = col;
    }
    for (i = 0; i < ds->btn_count; i++) {
        const ds5250_btn_t *bt = &ds->buttons[i];
        if (bt->active && row == bt->row && col >= bt->col_start && col <= bt->col_end) {
            if (reply_out && reply_max >= 3u) {
                ds->kbd_locked = 1u;
                return (int)ds5250_build_mdt_reply(ds, bt->aid, reply_out, reply_max);
            }
            return 1;
        }
    }
    return 0;
}

void ds5250_render_to_cells(const ds5250_t *ds, uint16_t *cell_ram,
                            uint8_t start_row, uint8_t num_rows)
{
    uint8_t r, c, oia_r;
    for (r = 0; r < num_rows && (uint8_t)(start_row + r) < ds->rows; r++) {
        uint8_t sr = (uint8_t)(start_row + r);
        for (c = 0; c < ds->cols; c++) {
            uint16_t src = (uint16_t)(sr * ds->cols + c);
            uint8_t g = pano5250_ebcdic_to_glyph(ds->codepage, ds->ebcdic[src]);
            cell_ram[src] = (uint16_t)(((uint16_t)ds->attr[src] << 8) | g);
        }
    }

    /* Overlay ENPTUI window border */
    if (ds->win_active && ds->win_r1 < ds->rows && ds->win_c1 < ds->cols) {
        cell_ram[ds->win_r0 * ds->cols + ds->win_c0] = (uint16_t)((R_COLOR_BLUE << 8) | G_TL);
        cell_ram[ds->win_r0 * ds->cols + ds->win_c1] = (uint16_t)((R_COLOR_BLUE << 8) | G_TR);
        cell_ram[ds->win_r1 * ds->cols + ds->win_c0] = (uint16_t)((R_COLOR_BLUE << 8) | G_BL);
        cell_ram[ds->win_r1 * ds->cols + ds->win_c1] = (uint16_t)((R_COLOR_BLUE << 8) | G_BR);
        for (c = (uint8_t)(ds->win_c0 + 1u); c < ds->win_c1; c++) {
            cell_ram[ds->win_r0 * ds->cols + c] = (uint16_t)((R_COLOR_BLUE << 8) | G_HLINE);
            cell_ram[ds->win_r1 * ds->cols + c] = (uint16_t)((R_COLOR_BLUE << 8) | G_HLINE);
        }
        for (r = (uint8_t)(ds->win_r0 + 1u); r < ds->win_r1; r++) {
            cell_ram[r * ds->cols + ds->win_c0] = (uint16_t)((R_COLOR_BLUE << 8) | G_VLINE);
            cell_ram[r * ds->cols + ds->win_c1] = (uint16_t)((R_COLOR_BLUE << 8) | G_VLINE);
        }
    }

    /* Overlay ENPTUI pushbuttons */
    for (r = 0; r < ds->btn_count; r++) {
        const ds5250_btn_t *bt = &ds->buttons[r];
        uint8_t col = bt->col_start;
        uint8_t li = 0u;
        while (bt->active && col <= bt->col_end && col < ds->cols) {
            uint8_t ch = (bt->label[li] != '\0') ? (uint8_t)bt->label[li++] : ' ';
            cell_ram[bt->row * ds->cols + col] = (uint16_t)(((R_COLOR_TURQ | R_RI) << 8) | ch);
            col++;
        }
    }

    /* Error line on bottom data row if active */
    if (ds->err_active) {
        uint8_t er = (uint8_t)(ds->rows - 1u);
        for (c = 0; c < 80u && c < ds->cols; c++) {
            uint8_t g = pano5250_ebcdic_to_glyph(ds->codepage, ds->err_line[c]);
            cell_ram[er * ds->cols + c] = (uint16_t)(((R_COLOR_RED | R_RI) << 8) | g);
        }
    }

    /* OIA row (row 24 in 25x80, row 27 in 28x132) */
    oia_r = ds->rows;
    for (c = 0; c < ds->cols; c++) {
        cell_ram[oia_r * ds->cols + c] = (uint16_t)((R_COLOR_WHITE << 8) | ' ');
    }
    cell_ram[oia_r * ds->cols + 1] = (uint16_t)((R_COLOR_WHITE << 8) | (ds->kbd_locked ? G_INH : G_OIA));
    for (c = 0; c < 12u && ds->oia_label[c] != '\0'; c++) {
        cell_ram[oia_r * ds->cols + 3u + c] = (uint16_t)((R_COLOR_WHITE << 8) | ds->oia_label[c]);
    }
    if (ds->insert_mode) {
        cell_ram[oia_r * ds->cols + 20u] = (uint16_t)((R_COLOR_YELLOW << 8) | G_INS);
    }
    if (ds->msg_wait) {
        cell_ram[oia_r * ds->cols + 22u] = (uint16_t)((R_COLOR_YELLOW << 8) | G_MSG);
    }
}
