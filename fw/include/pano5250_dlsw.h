/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room DLSw v1/v2 (RFC 1795 / RFC 2166) SSP API */

#ifndef PANO5250_DLSW_H
#define PANO5250_DLSW_H

#include <stdint.h>

#define DLSW_VER_INFO    0x31u /* v1 */
#define DLSW_VER_V2      0x32u /* v2 */
#define DLSW_HDR_INFO    0x30u /* 48-byte info header */
#define DLSW_HDR_CTRL    0x48u /* 72-byte control header */
#define DLSW_HDR_V1_CTRL 0x48u

/* RFC 1795 SSP message types */
#define SSP_CANUREACH_EX  0x03u
#define SSP_ICANREACH_EX  0x04u
#define SSP_REACH_ACK     0x05u
#define SSP_DGRMFRAME     0x06u
#define SSP_XIDFRAME      0x07u
#define SSP_CONTACT       0x08u
#define SSP_CONTACTED     0x09u
#define SSP_RESTART_DL    0x10u
#define SSP_DL_RESTARTED  0x11u
#define SSP_INFOFRAME     0x0Au
#define SSP_HALT_DL       0x0Eu
#define SSP_DL_HALTED     0x0Fu
#define SSP_IFCM          0x1Du
#define SSP_KEEPALIVE     0x1Eu
#define SSP_CAP_EXCHANGE  0x20u

typedef int (*dlsw_tx_fn)(void *ctx, const uint8_t *msg, uint16_t len);
typedef void (*dlsw_xid_cb)(void *ctx, const uint8_t *xid, uint16_t len);
typedef void (*dlsw_info_cb)(void *ctx, const uint8_t *data, uint16_t len);
typedef void (*dlsw_state_cb)(void *ctx, uint8_t contacted);

typedef enum {
    DLSW_IDLE = 0,
    DLSW_CAP_SENT,
    DLSW_RESOLVING,
    DLSW_CIRCUIT_EST,
    DLSW_CONTACTED
} dlsw_state_t;

typedef struct {
    dlsw_state_t  state;
    uint8_t       version;        /* 0x31=v1, 0x32=v2 */
    uint8_t       local_mac[6];
    uint8_t       remote_mac[6];
    uint8_t       local_sap;
    uint8_t       remote_sap;
    uint32_t      local_dlc_id;
    uint32_t      remote_dlc_id;
    uint8_t       peer_cap_ok;
    uint8_t       tx_window;      /* IFCM credits */
    uint8_t       rx_window;
    uint32_t      keepalive_rx;
    dlsw_tx_fn    tx_fn;
    void         *tx_ctx;
    dlsw_xid_cb   xid_cb;
    dlsw_info_cb  info_cb;
    dlsw_state_cb state_cb;
    void         *cb_ctx;
} dlsw_t;

void dlsw_init(dlsw_t *d, uint8_t version, const uint8_t local_mac[6],
               const uint8_t remote_mac[6], uint8_t lsap, uint8_t rsap,
               dlsw_tx_fn tx_fn, void *tx_ctx);
int dlsw_send_cap_exchange(dlsw_t *d);
int dlsw_send_canureach(dlsw_t *d);
int dlsw_send_xid(dlsw_t *d, const uint8_t *xid, uint16_t len);
int dlsw_send_contact(dlsw_t *d);
int dlsw_send_info(dlsw_t *d, const uint8_t *data, uint16_t len);
int dlsw_send_halt(dlsw_t *d);
int dlsw_send_keepalive(dlsw_t *d);
void dlsw_rx(dlsw_t *d, const uint8_t *msg, uint16_t len);

#endif /* PANO5250_DLSW_H */
