/* SPDX-License-Identifier: MIT */
/* Pano5250 — NXP ISP1760BE/ISP1761 + SMSC USB2513 Host Driver for Pano Logic G1 */
/* Adapted from David Kuder's G1 ISP1760BE driver and relicensed under MIT. */

#ifndef ISP1760_HOST_H
#define ISP1760_HOST_H

#include <stdint.h>

#define ISP_USB_SPEED_FULL    0u
#define ISP_USB_SPEED_LOW     1u
#define ISP_USB_SPEED_HIGH    2u

#define ISP_USB_MAX_DEVS      6u
#define ISP_USB_MAX_HID_EPS   4u
#define ISP_USB_MAX_INT_SLOTS 4u

typedef void (*isp_usb_log_fn_t)(const char *s);

typedef struct {
    uint8_t  iface;
    uint8_t  subclass;
    uint8_t  proto;
    uint8_t  ep_in;
    uint8_t  interval;
    uint8_t  dt_in;
    uint16_t mps_in;
    uint16_t rdesc_len;
} isp_usb_hid_ep_t;

typedef struct {
    uint8_t          addr;
    uint8_t          speed;
    uint8_t          parent_addr;
    uint8_t          parent_port;
    uint8_t          tt_hub;
    uint8_t          tt_port;
    uint8_t          is_hub;
    uint8_t          hub_ports;
    uint8_t          ep0_mps;
    uint16_t         vid;
    uint16_t         pid;
    uint8_t          has_hid;
    uint8_t          hid_ep_count;
    isp_usb_hid_ep_t hid_eps[ISP_USB_MAX_HID_EPS];
} isp_usb_dev_t;

typedef struct {
    uint32_t      chip_id;
    uint8_t       dcm_locked;
    uint8_t       root_connected;
    uint8_t       root_enabled;
    uint32_t      portsc1;
    uint8_t       dev_count;
    uint32_t      last_dw3;
    uint32_t      poll_cnt;
    uint32_t      int_active_mask;
    uint32_t      int_done_latch;
    uint8_t       hp_dev_idx;
    uint8_t       hp_port;
    isp_usb_dev_t devs[ISP_USB_MAX_DEVS];
} isp_usb_bus_t;

int isp_usb_host_init(isp_usb_bus_t *bus, isp_usb_log_fn_t log_fn);
int isp_usb_scan_bus(isp_usb_bus_t *bus);
int isp_usb_poll_hotplug(isp_usb_bus_t *bus);

int isp_usb_ctrl_xfer(isp_usb_bus_t *bus, const isp_usb_dev_t *dev,
                      uint8_t bmRequestType, uint8_t bRequest,
                      uint16_t wValue, uint16_t wIndex,
                      void *data, uint16_t wLength);

void isp_usb_int_in_clear_slots(isp_usb_bus_t *bus);
int  isp_usb_int_in_arm_slot(isp_usb_bus_t *bus, isp_usb_dev_t *dev,
                             uint8_t ep_idx, uint8_t slot);
int  isp_usb_int_in_poll_slot(isp_usb_bus_t *bus, isp_usb_dev_t *dev,
                              uint8_t ep_idx, uint8_t slot,
                              void *buf, uint16_t max_len);

#endif /* ISP1760_HOST_H */
