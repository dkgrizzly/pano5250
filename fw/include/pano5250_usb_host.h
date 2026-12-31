/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room USB3300/USB2514 Hub & HID Boot Keyboard/Mouse Host API */

#ifndef PANO5250_USB_HOST_H
#define PANO5250_USB_HOST_H

#include <stdint.h>

/* Transfer result codes matching pano5250_ulpi_host.v */
#define USB_RES_ACK   0u
#define USB_RES_NAK   1u
#define USB_RES_STALL 2u
#define USB_RES_ERR   3u

/* Token PIDs (4-bit uncomplemented) */
#define USB_PID_OUT   0x1u
#define USB_PID_IN    0x9u
#define USB_PID_SETUP 0xDu
#define USB_PID_DATA0 0x3u
#define USB_PID_DATA1 0xBu

#define USB_MAX_HID_EPS 6
#define USB_MAX_HUB_PORTS 4

typedef struct {
    uint8_t (*reg_rd)(void *ctx, uint8_t reg);
    void    (*reg_wr)(void *ctx, uint8_t reg, uint8_t val);
    uint8_t (*xfer)(void *ctx, uint8_t ls, uint8_t tok_pid, uint8_t data_pid,
                    uint8_t addr, uint8_t ep, const uint8_t *tx, uint8_t tx_len,
                    uint8_t *rx, uint8_t *rx_len);
    void    (*delay_ms)(void *ctx, uint32_t ms);
    void    (*set_ctrl)(void *ctx, uint32_t ctrl);
    uint32_t (*get_status)(void *ctx);
    uint32_t (*get_dbg)(void *ctx);
    void    (*set_ipg)(void *ctx, uint16_t ipg);
    uint32_t (*get_trace)(void *ctx);
    uint32_t (*get_diag2)(void *ctx);
    void    *ctx;
} usb_hal_t;

typedef void (*usb_key_cb_t)(void *ctx, uint8_t mods, uint8_t usage);
typedef void (*usb_mouse_cb_t)(void *ctx, int8_t dx, int8_t dy, uint8_t buttons);

typedef enum {
    USB_HID_NONE = 0,
    USB_HID_KBD  = 1,
    USB_HID_MOUSE = 2
} usb_hid_kind_t;

typedef struct {
    uint8_t        active;
    uint8_t        hub_port;   /* 0 = root direct, 1..4 = hub downstream */
    uint8_t        dev_addr;
    uint8_t        ep_num;
    uint8_t        max_pkt;
    uint8_t        low_speed;
    uint8_t        toggle;     /* 0=DATA0, 1=DATA1 */
    usb_hid_kind_t kind;
    uint8_t        prev_keys[6];
} usb_hid_ep_t;

typedef struct {
    usb_hal_t      hal;
    usb_key_cb_t   key_cb;
    usb_mouse_cb_t mouse_cb;
    void          *cb_ctx;

    uint16_t       phy_vid;
    uint16_t       phy_pid;
    uint8_t        phy_ok;
    uint8_t        hub_ok;
    uint8_t        hub_ports;
    uint8_t        port_conn[USB_MAX_HUB_PORTS + 1];
    uint8_t        cur_ls_mode;

    usb_hid_ep_t   eps[USB_MAX_HID_EPS];
    uint8_t        kbd_count;
    uint8_t        mouse_count;
    uint8_t        last_key_usage;
    uint8_t        dbg_step;
    uint8_t        dbg_info;
    uint8_t        dbg_ports;
    uint8_t        last_ctrl_fail;
    uint8_t        dbg_fail_ctrl;
    uint16_t       dbg_pstat;
    uint16_t       dbg_fail_usb;
    uint16_t       port_diag[USB_MAX_HUB_PORTS + 1];
    uint16_t       port_pstat[USB_MAX_HUB_PORTS + 1];
    uint16_t       port_usb_hi[USB_MAX_HUB_PORTS + 1];
    uint32_t       port_trace[USB_MAX_HUB_PORTS + 1];
    uint32_t       port_diag2[USB_MAX_HUB_PORTS + 1];
    uint32_t       hub_trace;
    uint32_t       hub_diag2;
    uint16_t       best_ipg;
    uint32_t       last_poll_ms;
    uint32_t       last_hub_ms;
} usb_host_t;

int usb_host_init(usb_host_t *h, const usb_hal_t *hal,
                  usb_key_cb_t key_cb, usb_mouse_cb_t mouse_cb, void *cb_ctx);
void usb_host_poll(usb_host_t *h, uint32_t now_ms);

#endif /* PANO5250_USB_HOST_H */
