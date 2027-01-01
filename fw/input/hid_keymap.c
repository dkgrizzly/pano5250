/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room USB HID 104-key, IBM 122-key, and mouse mapper */

#include "pano5250_hid.h"

static uint8_t hid_alpha_to_ascii(uint8_t usage, uint8_t shift)
{
    if (usage >= 0x04u && usage <= 0x1Du) {
        return (uint8_t)((shift ? 'A' : 'a') + (usage - 0x04u));
    }
    if (usage >= 0x1Eu && usage <= 0x26u) {
        static const char unsh[9] = "123456789";
        static const char shft[9] = "!@#$%^&*(";
        return (uint8_t)(shift ? shft[usage - 0x1Eu] : unsh[usage - 0x1Eu]);
    }
    switch (usage) {
        case 0x27u: return shift ? ')' : '0';
        case 0x2Cu: return ' ';
        case 0x2Du: return shift ? '_' : '-';
        case 0x2Eu: return shift ? '+' : '=';
        case 0x2Fu: return shift ? '{' : '[';
        case 0x30u: return shift ? '}' : ']';
        case 0x31u: return shift ? '|' : '\\';
        case 0x33u: return shift ? ':' : ';';
        case 0x34u: return shift ? '"' : '\'';
        case 0x35u: return shift ? '~' : '`';
        case 0x36u: return shift ? '<' : ',';
        case 0x37u: return shift ? '>' : '.';
        case 0x38u: return shift ? '?' : '/';
        default:    return 0u;
    }
}

static uint8_t pf_to_aid(uint8_t pf_num)
{
    if (pf_num >= 1u && pf_num <= 12u)  return (uint8_t)(0x30u + pf_num);
    if (pf_num >= 13u && pf_num <= 24u) return (uint8_t)(0xB0u + (pf_num - 12u));
    return 0u;
}

pano5250_key_event_t pano5250_hid_translate(uint8_t is_122key, uint8_t mods, uint8_t usage)
{
    pano5250_key_event_t ev;
    uint8_t shift = (uint8_t)((mods & (HID_MOD_LSHIFT | HID_MOD_RSHIFT)) != 0u);
    uint8_t ctrl  = (uint8_t)((mods & (HID_MOD_LCTRL  | HID_MOD_RCTRL))  != 0u);
    uint8_t alt   = (uint8_t)((mods & (HID_MOD_LALT   | HID_MOD_RALT))   != 0u);

    ev.kind  = KEY_ACT_NONE;
    ev.value = 0u;

    /* Alt+1..8 jumps directly to sessions 0..7 on both layouts */
    if (alt && usage >= 0x1Eu && usage <= 0x25u) {
        ev.kind  = KEY_ACT_SESS_JUMP;
        ev.value = (uint8_t)(usage - 0x1Eu);
        return ev;
    }
    /* Alt+J cycles to the next enabled session */
    if (alt && usage == 0x0Du) {
        ev.kind = KEY_ACT_SESS_NEXT;
        return ev;
    }
    /* Alt+S or dedicated menu key opens IBM 3488 Setup Mode */
    if ((alt && usage == 0x16u) || usage == 0x65u) {
        ev.kind = KEY_ACT_SETUP;
        return ev;
    }

    /* IBM 122-key dedicated F13-F24 (USB HID usages 0x68-0x73) */
    if (usage >= 0x68u && usage <= 0x73u) {
        ev.kind  = KEY_ACT_AID;
        ev.value = pf_to_aid((uint8_t)(13u + (usage - 0x68u)));
        return ev;
    }

    /* F1-F12 (USB HID usages 0x3A-0x45) */
    if (usage >= 0x3Au && usage <= 0x45u) {
        uint8_t pf = (uint8_t)(1u + (usage - 0x3Au));
        if (!is_122key && shift) pf = (uint8_t)(pf + 12u);
        ev.kind  = KEY_ACT_AID;
        ev.value = pf_to_aid(pf);
        return ev;
    }

    switch (usage) {
        case 0x28u: /* Main Enter -> Field Exit on 104-key unless Ctrl/122-key */
            if (is_122key) {
                ev.kind  = KEY_ACT_AID;
                ev.value = AID_ENTER;
            } else {
                ev.kind  = shift ? KEY_ACT_FIELD_EXIT : KEY_ACT_AID;
                ev.value = shift ? 0u : AID_ENTER;
            }
            return ev;
        case 0x58u: /* Keypad Enter -> Field Exit on 104-key, Enter on 122-key */
            ev.kind  = is_122key ? KEY_ACT_AID : KEY_ACT_FIELD_EXIT;
            ev.value = is_122key ? AID_ENTER : 0u;
            return ev;
        case 0x57u: ev.kind = KEY_ACT_FIELD_PLUS;  return ev;
        case 0x56u: ev.kind = KEY_ACT_FIELD_MINUS; return ev;
        case 0x29u: /* Esc -> Attn / SysReq / Reset */
            if (shift)      ev.kind = KEY_ACT_SYSREQ;
            else if (ctrl)  ev.kind = KEY_ACT_RESET;
            else            ev.kind = KEY_ACT_ATTN;
            return ev;
        case 0x2Au: ev.kind = KEY_ACT_BACKSPACE; return ev;
        case 0x4Cu: ev.kind = KEY_ACT_DELETE;    return ev;
        case 0x49u: ev.kind = KEY_ACT_INSERT;    return ev;
        case 0x2Bu: ev.kind = shift ? KEY_ACT_BACKTAB : KEY_ACT_TAB; return ev;
        case 0x4Au: ev.kind = KEY_ACT_HOME;      return ev;
        case 0x52u: ev.kind = KEY_ACT_UP;        return ev;
        case 0x51u: ev.kind = KEY_ACT_DOWN;      return ev;
        case 0x50u: ev.kind = KEY_ACT_LEFT;      return ev;
        case 0x4Fu: ev.kind = KEY_ACT_RIGHT;     return ev;
        case 0x4Bu: ev.kind = KEY_ACT_AID; ev.value = AID_ROLL_DOWN; return ev; /* PgUp */
        case 0x4Eu: ev.kind = KEY_ACT_AID; ev.value = AID_ROLL_UP;   return ev; /* PgDn */
        case 0x46u: ev.kind = KEY_ACT_AID; ev.value = AID_PRINT;     return ev;
        case 0x48u: ev.kind = KEY_ACT_AID; ev.value = AID_CLEAR;     return ev;
        case 0x75u: ev.kind = KEY_ACT_AID; ev.value = AID_HELP;      return ev; /* 122-key Help */
        case 0x78u: ev.kind = KEY_ACT_RESET;                         return ev; /* 122-key Reset */
        case 0xE4u: ev.kind = KEY_ACT_RESET;                         return ev; /* Right-Ctrl = Reset */
        case 0x77u: ev.kind = KEY_ACT_FIELD_EXIT;                    return ev; /* 122-key FieldExit */
        default: break;
    }

    {
        uint8_t ch = hid_alpha_to_ascii(usage, shift);
        if (ch != 0u) {
            ev.kind  = KEY_ACT_CHAR;
            ev.value = ch;
        }
    }
    return ev;
}

void pano5250_mouse_init(pano5250_mouse_t *m)
{
    m->x            = 640;
    m->y            = 512;
    m->row          = 12;
    m->col          = 40;
    m->left_click   = 0;
    m->prev_btn     = 0;
    m->visible      = 0;
    m->last_move_ms = 0;
}

static void mouse_apply_xy(pano5250_mouse_t *m, int16_t nx, int16_t ny, uint8_t buttons,
                           uint8_t mode_timing, uint8_t mode_132)
{
    int16_t max_w = mode_timing ? 1680 : 1280;
    int16_t max_h = mode_timing ? 1050 : 1024;
    int16_t x_off = mode_132 ? (mode_timing ? 246 : 46) : (mode_timing ? 200 : 0);
    int16_t y_off = mode_132 ? (mode_timing ? 77 : 64)  : (mode_timing ? 125 : 112);
    int16_t cw    = mode_132 ? 9 : 16;
    int16_t cols  = mode_132 ? 132 : 80;
    int16_t rows  = mode_132 ? 27 : 24;
    int16_t gx, gy, c, r;

    if (nx < 0) nx = 0;
    if (nx >= max_w) nx = (int16_t)(max_w - 1);
    if (ny < 0) ny = 0;
    if (ny >= max_h) ny = (int16_t)(max_h - 1);
    m->x = nx;
    m->y = ny;

    gx = (int16_t)(nx - x_off);
    gy = (int16_t)(ny - y_off);
    c  = (gx < 0) ? 0 : (int16_t)(gx / cw);
    r  = (gy < 0) ? 0 : (int16_t)(gy / 32);
    if (c >= cols) c = (int16_t)(cols - 1);
    if (r >= rows) r = (int16_t)(rows - 1);
    m->col = (uint8_t)c;
    m->row = (uint8_t)r;

    m->left_click = (uint8_t)(((buttons & 1u) != 0u) && ((m->prev_btn & 1u) == 0u));
    m->prev_btn   = buttons;
}

void pano5250_mouse_update(pano5250_mouse_t *m, int8_t dx, int8_t dy, uint8_t buttons,
                           uint8_t mode_timing, uint8_t mode_132)
{
    mouse_apply_xy(m, (int16_t)(m->x + dx), (int16_t)(m->y + dy), buttons, mode_timing, mode_132);
}

void pano5250_mouse_set_abs(pano5250_mouse_t *m, uint16_t abs_x, uint16_t abs_y, uint8_t buttons,
                            uint8_t mode_timing, uint8_t mode_132)
{
    mouse_apply_xy(m, (int16_t)abs_x, (int16_t)abs_y, buttons, mode_timing, mode_132);
}

void pano5250_mouse_show(pano5250_mouse_t *m, uint32_t now_ms)
{
    m->visible      = 1u;
    m->last_move_ms = now_ms;
}

void pano5250_mouse_hide(pano5250_mouse_t *m)
{
    m->visible = 0u;
}

void pano5250_mouse_tick(pano5250_mouse_t *m, uint32_t now_ms, uint32_t timeout_ms)
{
    if (m->visible && (uint32_t)(now_ms - m->last_move_ms) >= timeout_ms) {
        m->visible = 0u;
    }
}
