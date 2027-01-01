/* SPDX-License-Identifier: MIT */
/* Pano5250 — Boot and Full Report Protocol USB HID Parser & Decoder */
/* Adapted from David Kuder's G1 USB HID implementation and relicensed under MIT. */

#ifndef HID_REPORT_H
#define HID_REPORT_H

#include <stdint.h>

#ifndef HID_MAX_REPORTS
#define HID_MAX_REPORTS     4u
#endif
#ifndef HID_MAX_BUTTONS
#define HID_MAX_BUTTONS     8u
#endif
#define HID_MAX_KEY_ARRAY   16u
#define HID_MAX_ACTIVE_KEYS 16u
#ifndef HID_MAX_SLOTS
#define HID_MAX_SLOTS       4u
#endif

#define HID_CAP_KEYBOARD      (1u << 0)
#define HID_CAP_MOUSE_REL     (1u << 1)
#define HID_CAP_TABLET_ABS    (1u << 2)
#define HID_CAP_BOOT_FALLBACK (1u << 3)

#define HID_EVT_NONE  0u
#define HID_EVT_KEY   1u
#define HID_EVT_MOUSE 2u

#define HID_FIELD_PRESENT 0x01u
#define HID_FIELD_SIGNED  0x02u

typedef struct {
    int32_t  logical_min;
    int32_t  logical_max;
    uint16_t bit_offset;
    uint8_t  bit_size;
    uint8_t  flags;
} hid_field_t;

typedef struct {
    uint8_t     report_id;
    uint8_t     kinds;
    uint16_t    total_bits;

    uint8_t     has_mod_bits;
    uint16_t    mod_bit_offset;
    uint8_t     key_array_count;
    uint16_t    key_array_bit_offset;
    uint8_t     nkro_present;
    uint8_t     nkro_usage_min;
    uint16_t    nkro_bit_offset;
    uint16_t    nkro_bit_count;

    uint8_t     button_count;
    uint16_t    button_bit_offset[HID_MAX_BUTTONS];
    hid_field_t axis_x;
    hid_field_t axis_y;
    uint16_t    tip_bit_offset;
    uint8_t     tip_present;
    uint16_t    wheel_bit_offset;
    uint8_t     wheel_bit_size;
    uint8_t     wheel_flags;
} hid_input_report_t;

typedef struct {
    uint8_t            valid;
    uint8_t            is_boot;
    uint8_t            has_report_ids;
    uint8_t            cap_flags;
    uint8_t            report_count;
    hid_input_report_t reports[HID_MAX_REPORTS];

#ifndef HID_NO_LED_OUT
    uint8_t            has_led_out;
    uint8_t            led_report_id;
    uint16_t           led_out_bits;
    uint16_t           led_bit_offset[5];
#endif
} hid_device_caps_t;

typedef struct {
    hid_device_caps_t caps;
    uint8_t           active_mods;
    uint8_t           active_key_count;
    uint8_t           active_keys[HID_MAX_ACTIVE_KEYS];
    uint8_t           last_buttons;
    uint16_t          screen_w;
    uint16_t          screen_h;
} hid_input_state_t;

typedef struct {
    uint8_t type;
    uint8_t down;
    uint8_t usage;
    uint8_t mods;
    uint8_t is_mod;
    uint8_t buttons;
    uint8_t has_motion;
    uint8_t has_buttons;
    uint8_t is_abs;
    int16_t dx;
    int16_t dy;
    int16_t wheel_v;
} hid_decoded_evt_t;

int      hid_parse_report_descriptor(const uint8_t *desc, uint16_t len, hid_device_caps_t *out);
void     hid_init_boot_keyboard(hid_device_caps_t *out);
void     hid_init_boot_mouse(hid_device_caps_t *out);
void     hid_input_state_init(hid_input_state_t *st, const hid_device_caps_t *caps,
                              uint16_t screen_w, uint16_t screen_h);
uint32_t hid_decode_report(hid_input_state_t *st, const uint8_t *report, uint16_t len,
                           hid_decoded_evt_t *out_events, uint32_t max_events);

#ifndef HID_REPORT_HOST_ONLY
#include "isp1760_host.h"

typedef void (*hid_evt_cb_t)(void *ctx, uint8_t slot, const hid_decoded_evt_t *ev);

typedef struct {
    uint8_t           active;
    uint8_t           dev_idx;
    uint8_t           ep_idx;
    uint8_t           slot;
    hid_input_state_t state;
} hid_slot_ctx_t;

typedef struct {
    uint8_t        slot_count;
    hid_slot_ctx_t slots[HID_MAX_SLOTS];
} hid_bus_mgr_t;

uint8_t hid_bus_attach_all(hid_bus_mgr_t *mgr, isp_usb_bus_t *bus,
                           uint16_t screen_w, uint16_t screen_h,
                           uint8_t *rdesc_buf, uint16_t rdesc_max,
                           isp_usb_log_fn_t log_fn);
void    hid_bus_poll(hid_bus_mgr_t *mgr, isp_usb_bus_t *bus,
                     hid_evt_cb_t cb, void *ctx);
#endif

#endif /* HID_REPORT_H */
