/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room IEEE 802.2 LLC2 state machine API */

#ifndef PANO5250_LLC2_H
#define PANO5250_LLC2_H

#include <stdint.h>

typedef int (*llc2_tx_fn)(void *ctx, const uint8_t *pdu, uint16_t len);
typedef void (*llc2_data_cb)(void *ctx, const uint8_t *data, uint16_t len);
typedef void (*llc2_xid_cb)(void *ctx, const uint8_t *xid, uint16_t len, uint8_t is_resp);
typedef void (*llc2_event_cb)(void *ctx, uint8_t connected);

typedef enum {
    LLC2_DISCONNECTED = 0,
    LLC2_WAIT_UA_SABME,
    LLC2_CONNECTED,
    LLC2_WAIT_UA_DISC
} llc2_state_t;

typedef struct {
    llc2_state_t  state;
    uint8_t       local_sap;
    uint8_t       remote_sap;
    uint8_t       vs;             /* mod-128 send seq */
    uint8_t       vr;             /* mod-128 recv seq */
    uint8_t       va;             /* mod-128 last acked */
    uint8_t       window_k;       /* default 7 */
    uint8_t       remote_busy;    /* RNR received */
    uint8_t       rej_sent;
    uint32_t      t1_ms;
    uint32_t      t1_elapsed;
    uint32_t      ti_ms;
    uint32_t      ti_elapsed;
    uint8_t       n2_max;
    uint8_t       retries;
    uint8_t       last_i_buf[512];
    uint16_t      last_i_len;
    uint8_t       last_i_valid;
    uint32_t      rx_rej_count;
    uint32_t      tx_retx_count;
    llc2_tx_fn    tx_fn;
    void         *tx_ctx;
    llc2_data_cb  data_cb;
    llc2_xid_cb   xid_cb;
    llc2_event_cb event_cb;
    void         *cb_ctx;
} llc2_t;

void llc2_init(llc2_t *l, uint8_t local_sap, uint8_t remote_sap,
               llc2_tx_fn tx_fn, void *tx_ctx);
int llc2_send_xid(llc2_t *l, const uint8_t *xid, uint16_t len, uint8_t is_resp);
int llc2_send_test(llc2_t *l, const uint8_t *data, uint16_t len, uint8_t is_resp);
int llc2_connect(llc2_t *l);
int llc2_disconnect(llc2_t *l);
int llc2_send_i(llc2_t *l, const uint8_t *data, uint16_t len);
void llc2_rx(llc2_t *l, const uint8_t *pdu, uint16_t len);
void llc2_tick(llc2_t *l, uint32_t delta_ms);

#endif /* PANO5250_LLC2_H */
