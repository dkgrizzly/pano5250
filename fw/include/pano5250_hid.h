/* SPDX-License-Identifier: MIT */
/* Pano5250 — USB HID 104-key, 122-key IBM terminal, and mouse input API */

#ifndef PANO5250_HID_H
#define PANO5250_HID_H

#include <stdint.h>

/* HID modifier bits */
#define HID_MOD_LCTRL  (1u << 0)
#define HID_MOD_LSHIFT (1u << 1)
#define HID_MOD_LALT   (1u << 2)
#define HID_MOD_RCTRL  (1u << 4)
#define HID_MOD_RSHIFT (1u << 5)
#define HID_MOD_RALT   (1u << 6)

typedef enum {
    KEY_ACT_NONE = 0,
    KEY_ACT_CHAR,
    KEY_ACT_AID,
    KEY_ACT_FIELD_EXIT,
    KEY_ACT_FIELD_PLUS,
    KEY_ACT_FIELD_MINUS,
    KEY_ACT_BACKSPACE,
    KEY_ACT_DELETE,
    KEY_ACT_INSERT,
    KEY_ACT_TAB,
    KEY_ACT_BACKTAB,
    KEY_ACT_UP,
    KEY_ACT_DOWN,
    KEY_ACT_LEFT,
    KEY_ACT_RIGHT,
    KEY_ACT_HOME,
    KEY_ACT_RESET,
    KEY_ACT_ATTN,
    KEY_ACT_SYSREQ,
    KEY_ACT_SETUP,
    KEY_ACT_SESS_JUMP,
    KEY_ACT_SESS_NEXT
} pano5250_key_kind_t;

/* IBM 5250 AID byte constants */
#define AID_ENTER     0xF1u
#define AID_HELP      0xF3u
#define AID_ROLL_DOWN 0xF4u
#define AID_ROLL_UP   0xF5u
#define AID_PRINT     0xF6u
#define AID_CLEAR     0xBDu
#define AID_PF1       0x31u
#define AID_PF12      0x3Cu
#define AID_PF13      0xB1u
#define AID_PF24      0xBCu

typedef struct {
    pano5250_key_kind_t kind;
    uint8_t             value; /* ASCII char, AID code, or session index */
} pano5250_key_event_t;

typedef struct {
    int16_t  x;
    int16_t  y;
    uint8_t  row;
    uint8_t  col;
    uint8_t  left_click;
    uint8_t  prev_btn;
    uint8_t  visible;
    uint32_t last_move_ms;
} pano5250_mouse_t;

pano5250_key_event_t pano5250_hid_translate(uint8_t is_122key, uint8_t mods, uint8_t usage);

void pano5250_mouse_init(pano5250_mouse_t *m);
void pano5250_mouse_update(pano5250_mouse_t *m, int8_t dx, int8_t dy, uint8_t buttons,
                           uint8_t mode_timing, uint8_t mode_132);
void pano5250_mouse_set_abs(pano5250_mouse_t *m, uint16_t abs_x, uint16_t abs_y, uint8_t buttons,
                            uint8_t mode_timing, uint8_t mode_132);
void pano5250_mouse_show(pano5250_mouse_t *m, uint32_t now_ms);
void pano5250_mouse_hide(pano5250_mouse_t *m);
void pano5250_mouse_tick(pano5250_mouse_t *m, uint32_t now_ms, uint32_t timeout_ms);

#endif /* PANO5250_HID_H */
