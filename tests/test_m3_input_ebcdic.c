/* SPDX-License-Identifier: MIT */
/* Pano5250 — Host unit tests for M3 USB HID keyboards, mouse, and EBCDIC */

#include <stdio.h>
#include "pano5250_ebcdic.h"
#include "pano5250_hid.h"

static int fails = 0;

static void check_eq(const char *name, uint32_t got, uint32_t exp)
{
    if (got != exp) {
        fprintf(stderr, "FAIL [%s]: got 0x%x, expected 0x%x\n", name, got, exp);
        fails++;
    }
}

int main(void)
{
    int cp;
    pano5250_key_event_t ev;
    pano5250_mouse_t m;

    /* Check all 7 codepages round-trip ASCII letters & digits */
    for (cp = 0; cp < CP_COUNT; cp++) {
        const char *sample = "HELLO5250abcxyz0123456789.,:";
        const char *p;
        for (p = sample; *p != '\0'; p++) {
            uint8_t e = pano5250_glyph_to_ebcdic((pano5250_cp_t)cp, (uint8_t)*p);
            uint8_t g = pano5250_ebcdic_to_glyph((pano5250_cp_t)cp, e);
            check_eq(pano5250_cp_name((pano5250_cp_t)cp), g, (uint8_t)*p);
        }
    }

    /* National & Euro specific glyphs matching M0 font ROM */
    check_eq("CP285 pound", pano5250_ebcdic_to_glyph(CP_285, 0x5Bu), GLYPH_POUND);
    check_eq("CP1140 euro", pano5250_ebcdic_to_glyph(CP_1140, 0x9Fu), GLYPH_EURO);
    check_eq("CP1148 euro", pano5250_ebcdic_to_glyph(CP_1148, 0x9Fu), GLYPH_EURO);
    check_eq("CP273 A-umlaut", pano5250_ebcdic_to_glyph(CP_273, 0x4Au), GLYPH_AUML);
    check_eq("CP297 e-acute", pano5250_ebcdic_to_glyph(CP_297, 0xC0u), GLYPH_EACUTE);
    check_eq("CP500 lbracket", pano5250_ebcdic_to_glyph(CP_500, 0x4Au), '[');

    /* PC 104-key mappings */
    ev = pano5250_hid_translate(0, 0, 0x3Au); /* F1 */
    check_eq("104 F1 kind", ev.kind, KEY_ACT_AID);
    check_eq("104 F1 aid",  ev.value, AID_PF1);
    ev = pano5250_hid_translate(0, HID_MOD_LSHIFT, 0x45u); /* Shift+F12 -> PF24 */
    check_eq("104 SF12 aid", ev.value, AID_PF24);
    ev = pano5250_hid_translate(0, 0, 0x58u); /* Keypad Enter -> Field Exit */
    check_eq("104 KP Enter", ev.kind, KEY_ACT_FIELD_EXIT);
    ev = pano5250_hid_translate(0, HID_MOD_LALT, 0x21u); /* Alt+4 -> Session 3 */
    check_eq("Alt+4 jump", ev.kind, KEY_ACT_SESS_JUMP);
    check_eq("Alt+4 idx",  ev.value, 3u);
    ev = pano5250_hid_translate(0, HID_MOD_LALT, 0x0Du); /* Alt+J -> Next Session */
    check_eq("Alt+J next", ev.kind, KEY_ACT_SESS_NEXT);

    /* IBM 122-key mappings */
    ev = pano5250_hid_translate(1, 0, 0x68u); /* F13 */
    check_eq("122 F13 aid", ev.value, AID_PF13);
    ev = pano5250_hid_translate(1, 0, 0x73u); /* F24 */
    check_eq("122 F24 aid", ev.value, AID_PF24);
    ev = pano5250_hid_translate(1, 0, 0x77u); /* dedicated Field Exit */
    check_eq("122 FieldExit", ev.kind, KEY_ACT_FIELD_EXIT);
    ev = pano5250_hid_translate(1, 0, 0x75u); /* Help */
    check_eq("122 Help", ev.value, AID_HELP);

    /* Mouse translation in 25x80 and 28x132 */
    pano5250_mouse_init(&m);
    m.x = 0; m.y = 112;
    pano5250_mouse_update(&m, 16, 32, 1, 0, 0);
    check_eq("Mouse 80 row", m.row, 1u);
    check_eq("Mouse 80 col", m.col, 1u);
    check_eq("Mouse click",  m.left_click, 1u);
    pano5250_mouse_update(&m, 0, 0, 1, 0, 0);
    check_eq("Mouse hold no reclick", m.left_click, 0u);

    m.x = 46; m.y = 64;
    pano5250_mouse_update(&m, 18, 64, 0, 0, 1);
    check_eq("Mouse 132 row", m.row, 2u);
    check_eq("Mouse 132 col", m.col, 2u);

    printf("Pano5250 M3 HID & EBCDIC test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
