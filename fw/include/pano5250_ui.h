/* SPDX-License-Identifier: MIT */
/* Pano5250 — IBM 3488-style text Setup Mode menu API */

#ifndef PANO5250_UI_H
#define PANO5250_UI_H

#include <stdint.h>
#include "pano5250_ptcf.h"

#define SETUP_ROWS 25
#define SETUP_COLS 80

typedef enum {
    SETUP_PAGE_MAIN = 0,
    SETUP_PAGE_SESSIONS,
    SETUP_PAGE_NETWORK,
    SETUP_PAGE_SNA_DLSW,
    SETUP_PAGE_DISPLAY,
    SETUP_PAGE_KEYBOARD,
    SETUP_PAGE_PRINTER
} setup_page_t;

typedef enum {
    SETUP_KEY_NONE = 0,
    SETUP_KEY_UP,
    SETUP_KEY_DOWN,
    SETUP_KEY_LEFT,
    SETUP_KEY_RIGHT,
    SETUP_KEY_ENTER,
    SETUP_KEY_ESC,
    SETUP_KEY_BACKSPACE,
    SETUP_KEY_F3_EXIT,
    SETUP_KEY_F10_SAVE,
    SETUP_KEY_VIDEO_CYCLE
} setup_key_t;

typedef struct {
    setup_page_t page;
    uint8_t      cursor_item;
    uint8_t      dirty;
    uint8_t      save_req;
    uint8_t      exit_req;

    /* Inline IP/port text editing state */
    uint8_t      edit_active;
    uint8_t      edit_len;
    char         edit_buf[20];
    uint8_t      status_kind; /* 0=none, 1=saved, 2=flash err, 3=invalid input */

    /* Display options */
    uint8_t      palette;     /* 0=7-color, 1=green, 2=amber, 3=white */
    uint8_t      scanlines;   /* 0/1 */
    uint8_t      mode_132;    /* 0/1 */
    uint8_t      cursor_blk;  /* 0=underline, 1=block */
    uint8_t      keyclick;    /* 0/1 */
    uint8_t      debug_oia;   /* 0=3488 InfoWindow II OIA, 1=debug telemetry */
    uint8_t      video_mode;  /* 0=1440x800, 1=720x400, 2=1280x960, 3=640x480 */

    /* Keyboard & codepage */
    uint8_t      kbd_122;     /* 0=104-key, 1=122-key */
    uint8_t      codepage_idx;/* 0..6 */

    /* Network options (static editable, live shown when DHCP active) */
    uint8_t      dhcp;        /* 0/1 */
    uint8_t      transport;   /* 0=TN5250E, 1=TN5250S, 2=DLSw, 3=Raw LLC2 */
    uint8_t      static_ip[4];
    uint8_t      netmask[4];
    uint8_t      gateway[4];
    uint8_t      dns_ip[4];
    uint8_t      live_ip[4];
    uint8_t      live_mask[4];
    uint8_t      live_gw[4];
    uint8_t      live_dns[4];

    /* Session host target (mirrored from sess[0] for callers that check top-level fields) */
    uint8_t      host_ip[4];
    uint16_t     host_port;
    uint8_t      broker_active;
    uint8_t      broker_ip[4];
    uint16_t     broker_port;

    /* Per-session display profiles (0..3) */
    uint8_t      sess_enabled[4];
    uint8_t      sess_host_ip[4][4];
    uint16_t     sess_host_port[4];
    char         sess_devname[4][12];
    uint8_t      sess_mode_132[4];

    /* SNA/DLSw options */
    uint8_t      pu_type;     /* 0=PU2.0 (XID0), 1=PU2.1 (XID3) */
    uint8_t      sap;         /* default 0x04 */
    uint16_t     max_btu;     /* 521 / 1033 / 2057 */

    /* Background printer session & output options (profiles[4]) */
    uint8_t      print_mode;  /* 0=LPR 515, 1=Raw TCP 9100 */
    uint8_t      pr_enabled;
    uint8_t      pr_host_ip[4];
    uint16_t     pr_host_port;
    char         pr_devname[12];
    uint8_t      pr_ip[4];
    uint16_t     pr_port;
    char         pr_queue[16];
    uint8_t      active_sess; /* 0..3 selected on Sessions page */
} setup_ui_t;

void setup_ui_init(setup_ui_t *ui);
void setup_ui_sync_from_ptcf(setup_ui_t *ui, const ptcf_config_t *cfg);
void setup_ui_sync_to_ptcf(const setup_ui_t *ui, ptcf_config_t *cfg);
void setup_ui_handle_key(setup_ui_t *ui, setup_key_t key);
void setup_ui_handle_char(setup_ui_t *ui, char ch);
void setup_ui_render(const setup_ui_t *ui, uint16_t cells[SETUP_ROWS * SETUP_COLS]);
void setup_ui_render_mmio(const setup_ui_t *ui, volatile uint32_t *mmio_cells);

#endif /* PANO5250_UI_H */
