/* SPDX-License-Identifier: MIT */
/* Pano5250 — Host unit test for G1 Boot & Full Report Protocol USB HID */

#include <stdio.h>
#include <stdint.h>
#include "pano5250_hid.h"
#include "hid_report.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(int cond, const char *name)
{
    if (cond) {
        g_pass++;
    } else {
        printf("FAIL: %s\n", name);
        g_fail++;
    }
}

static void test_boot_keyboard(void)
{
    hid_device_caps_t caps;
    hid_input_state_t st;
    hid_decoded_evt_t ev[8];
    uint8_t rep_down[8] = {0x02u, 0x00u, 0x04u, 0u, 0u, 0u, 0u, 0u}; /* LShift + 'a' -> 'A' */
    uint8_t rep_up[8]   = {0u};
    uint32_t n;
    pano5250_key_event_t kev;

    hid_init_boot_keyboard(&caps);
    hid_input_state_init(&st, &caps, 1280u, 1024u);

    n = hid_decode_report(&st, rep_down, 8u, ev, 8u);
    check(n == 2u, "boot kbd down count");
    check(ev[0].type == HID_EVT_KEY && ev[0].is_mod && ev[0].down, "boot kbd mod down");
    check(ev[1].type == HID_EVT_KEY && !ev[1].is_mod && ev[1].down && ev[1].usage == 0x04u, "boot kbd key down");
    kev = pano5250_hid_translate(0u, ev[1].mods, ev[1].usage);
    check(kev.kind == KEY_ACT_CHAR && kev.value == 'A', "boot kbd shift-A translate");

    n = hid_decode_report(&st, rep_up, 8u, ev, 8u);
    check(n == 2u && !ev[0].down && !ev[1].down, "boot kbd release");

    /* Right-Ctrl (mod bit 4 = 0x10 -> usage 0xE4) maps to PC122 Reset */
    {
        uint8_t rep_rctrl[8] = {0x10u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
        n = hid_decode_report(&st, rep_rctrl, 8u, ev, 8u);
        check(n == 1u && ev[0].type == HID_EVT_KEY && ev[0].is_mod && ev[0].down && ev[0].usage == 0xE4u,
              "boot kbd rctrl down");
        kev = pano5250_hid_translate(0u, ev[0].mods, ev[0].usage);
        check(kev.kind == KEY_ACT_RESET, "rctrl 104-key -> reset");
        kev = pano5250_hid_translate(1u, ev[0].mods, ev[0].usage);
        check(kev.kind == KEY_ACT_RESET, "rctrl 122-key -> reset");
    }
}

static void test_boot_mouse(void)
{
    hid_device_caps_t caps;
    hid_input_state_t st;
    hid_decoded_evt_t ev[4];
    pano5250_mouse_t m;
    uint8_t rep[3] = {0x01u, 16u, (uint8_t)(-32)};
    uint32_t n;

    hid_init_boot_mouse(&caps);
    hid_input_state_init(&st, &caps, 1280u, 1024u);
    pano5250_mouse_init(&m);

    n = hid_decode_report(&st, rep, 3u, ev, 4u);
    check(n == 1u && ev[0].type == HID_EVT_MOUSE && !ev[0].is_abs, "boot mouse evt");
    check(ev[0].dx == 16 && ev[0].dy == -32 && ev[0].buttons == 1u, "boot mouse delta+btn");
    pano5250_mouse_update(&m, (int8_t)ev[0].dx, (int8_t)ev[0].dy, ev[0].buttons, 0u, 0u);
    check(m.left_click == 1u && m.x == 656 && m.y == 480, "boot mouse click+pos");
}

static void test_full_rpt_nkro_with_id(void)
{
    /* Report ID 1: 8 modifier bits + 120 NKRO 1-bit keys starting at usage 0x04 */
    static const uint8_t desc[] = {
        0x05, 0x01,       /* Usage Page (Generic Desktop) */
        0x09, 0x06,       /* Usage (Keyboard) */
        0xA1, 0x01,       /* Collection (Application) */
        0x85, 0x01,       /*   Report ID (1) */
        0x05, 0x07,       /*   Usage Page (Keyboard) */
        0x19, 0xE0,       /*   Usage Minimum (E0) */
        0x29, 0xE7,       /*   Usage Maximum (E7) */
        0x15, 0x00,       /*   Logical Minimum (0) */
        0x25, 0x01,       /*   Logical Maximum (1) */
        0x75, 0x01,       /*   Report Size (1) */
        0x95, 0x08,       /*   Report Count (8) */
        0x81, 0x02,       /*   Input (Data,Var,Abs) */
        0x19, 0x04,       /*   Usage Minimum (04) */
        0x29, 0x7B,       /*   Usage Maximum (7B) */
        0x75, 0x01,       /*   Report Size (1) */
        0x95, 0x78,       /*   Report Count (120) */
        0x81, 0x02,       /*   Input (Data,Var,Abs) */
        0xC0              /* End Collection */
    };
    hid_device_caps_t caps;
    hid_input_state_t st;
    hid_decoded_evt_t ev[8];
    uint8_t rep[17] = {0};
    uint32_t n;

    check(hid_parse_report_descriptor(desc, (uint16_t)sizeof(desc), &caps) == 0, "nkro parse ok");
    check(caps.has_report_ids && (caps.cap_flags & HID_CAP_KEYBOARD), "nkro flags");
    check(caps.reports[0].nkro_present, "nkro present");

    hid_input_state_init(&st, &caps, 1280u, 1024u);
    rep[0] = 0x01u; /* Report ID 1 */
    rep[1] = 0x00u; /* Mods */
    rep[2] = 0x01u; /* bit 0 of NKRO = usage 0x04 ('a') */
    rep[6] = 0x02u; /* bit 33 of NKRO = usage 0x25 ('8') */
    n = hid_decode_report(&st, rep, (uint16_t)sizeof(rep), ev, 8u);
    check(n == 2u && ev[0].usage == 0x04u && ev[1].usage == 0x25u, "nkro decode two keys");
}

static void test_full_rpt_abs_pointer(void)
{
    /* GL.iNet KVM / USB HID absolute tablet pointer: 3 buttons + 5 pad + 16-bit X,Y (0..32767) */
    static const uint8_t desc[] = {
        0x05, 0x01,       /* Usage Page (Generic Desktop) */
        0x09, 0x02,       /* Usage (Mouse) */
        0xA1, 0x01,       /* Collection (Application) */
        0x85, 0x02,       /*   Report ID (2) */
        0x05, 0x09,       /*   Usage Page (Button) */
        0x19, 0x01,       /*   Usage Min (1) */
        0x29, 0x03,       /*   Usage Max (3) */
        0x15, 0x00,       /*   Logical Min (0) */
        0x25, 0x01,       /*   Logical Max (1) */
        0x75, 0x01,       /*   Report Size (1) */
        0x95, 0x03,       /*   Report Count (3) */
        0x81, 0x02,       /*   Input (Data,Var,Abs) */
        0x75, 0x05,       /*   Report Size (5) */
        0x95, 0x01,       /*   Report Count (1) */
        0x81, 0x01,       /*   Input (Const) */
        0x05, 0x01,       /*   Usage Page (Generic Desktop) */
        0x09, 0x30,       /*   Usage (X) */
        0x09, 0x31,       /*   Usage (Y) */
        0x15, 0x00,       /*   Logical Min (0) */
        0x26, 0xFF, 0x7F, /*   Logical Max (32767) */
        0x75, 0x10,       /*   Report Size (16) */
        0x95, 0x02,       /*   Report Count (2) */
        0x81, 0x02,       /*   Input (Data,Var,Abs) */
        0xC0              /* End Collection */
    };
    hid_device_caps_t caps;
    hid_input_state_t st;
    hid_decoded_evt_t ev[4];
    pano5250_mouse_t m;
    /* Center (16384, 16384) + Left button */
    uint8_t rep[6] = {0x02u, 0x01u, 0x00u, 0x40u, 0x00u, 0x40u};
    uint32_t n;

    check(hid_parse_report_descriptor(desc, (uint16_t)sizeof(desc), &caps) == 0, "abs parse ok");
    check((caps.cap_flags & HID_CAP_TABLET_ABS) != 0u, "abs flag set");

    hid_input_state_init(&st, &caps, 1280u, 1024u);
    pano5250_mouse_init(&m);

    n = hid_decode_report(&st, rep, (uint16_t)sizeof(rep), ev, 4u);
    check(n == 1u && ev[0].type == HID_EVT_MOUSE && ev[0].is_abs, "abs mouse evt");
    check(ev[0].dx >= 639 && ev[0].dx <= 641 && ev[0].dy >= 511 && ev[0].dy <= 513, "abs scaled center");
    check(ev[0].buttons == 1u && ev[0].has_buttons, "abs button down");

    pano5250_mouse_set_abs(&m, (uint16_t)ev[0].dx, (uint16_t)ev[0].dy, ev[0].buttons, 0u, 0u);
    check(m.left_click == 1u && (m.col == 39u || m.col == 40u) && m.row == 12u, "abs maps to center cell");
}

static void test_8bitdo_multi_report_nkro(void)
{
    /* Multi-report interface: ID 1 Consumer, ID 2 System, ID 3 6KRO kbd, ID 4 17-byte NKRO kbd */
    static const uint8_t desc[] = {
        /* ID 1: Consumer Control (kinds == 0, recyclable) */
        0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x01,
        0x15, 0x00, 0x26, 0xFF, 0x03, 0x19, 0x00, 0x2A, 0xFF, 0x03,
        0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0,
        /* ID 2: System Control (kinds == 0, recyclable) */
        0x05, 0x01, 0x09, 0x80, 0xA1, 0x01, 0x85, 0x02,
        0x15, 0x00, 0x25, 0x01, 0x19, 0x81, 0x29, 0x83,
        0x75, 0x01, 0x95, 0x03, 0x81, 0x02, 0x95, 0x05, 0x81, 0x03, 0xC0,
        /* ID 3: 6KRO Keyboard */
        0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x03,
        0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
        0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
        0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
        0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65,
        0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0,
        /* ID 4: 17-byte NKRO Keyboard (ID + mods + 120-bit bitmap) */
        0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x04,
        0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
        0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
        0x19, 0x00, 0x29, 0x77, 0x75, 0x01, 0x95, 0x78, 0x81, 0x02,
        0xC0
    };
    hid_device_caps_t caps;
    hid_input_state_t st;
    hid_decoded_evt_t ev[8];
    uint8_t rep3[9] = {0x03u, 0x00u, 0x00u, 0x04u, 0u, 0u, 0u, 0u, 0u}; /* 'a' */
    uint8_t rep4[17] = {0};
    uint32_t n;

    check(hid_parse_report_descriptor(desc, (uint16_t)sizeof(desc), &caps) == 0, "8bitdo parse ok");
    check((caps.cap_flags & HID_CAP_KEYBOARD) != 0u, "8bitdo kbd cap");

    hid_input_state_init(&st, &caps, 1280u, 960u);
    n = hid_decode_report(&st, rep3, (uint16_t)sizeof(rep3), ev, 8u);
    check(n == 1u && ev[0].down && ev[0].usage == 0x04u, "8bitdo 6kro 'a' down");
    rep3[3] = 0u;
    (void)hid_decode_report(&st, rep3, (uint16_t)sizeof(rep3), ev, 8u);

    /* ID 4 NKRO: bit 4 = usage 0x04 ('a'), bit 22 = usage 0x16 ('s') */
    rep4[0] = 0x04u;
    rep4[2] = 0x10u; /* byte 2 bit 4 -> usage 0x04 */
    rep4[4] = 0x40u; /* byte 4 bit 6 -> usage 16+6=22 (0x16) */
    n = hid_decode_report(&st, rep4, (uint16_t)sizeof(rep4), ev, 8u);
    check(n == 2u && ev[0].down && ev[0].usage == 0x04u && ev[1].usage == 0x16u, "8bitdo nkro two keys");
}

int main(void)
{
    test_boot_keyboard();
    test_boot_mouse();
    test_full_rpt_nkro_with_id();
    test_full_rpt_abs_pointer();
    test_8bitdo_multi_report_nkro();
    printf("=============================================\n");
    printf("Pano5250 G1 USB HID Test: %d PASS, %d FAIL\n", g_pass, g_fail);
    printf("=============================================\n");
    return (g_fail == 0) ? 0 : 1;
}
