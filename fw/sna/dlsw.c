/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room DLSw v1/v2 (RFC 1795 / RFC 2166) SSP engine */

#include "pano5250_mem.h"
#include "pano5250_dlsw.h"

static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v & 0xFFu);
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t rd32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void build_ctrl_hdr(const dlsw_t *d, uint8_t *h, uint8_t msg_type,
                           uint16_t msg_len, uint8_t flow_ctrl)
{
    memset(h, 0, DLSW_HDR_CTRL);
    h[0] = d->version;
    h[1] = DLSW_HDR_CTRL;
    wr16(h + 2, msg_len);
    wr32(h + 4, 0x01u);             /* Remote transport ID */
    wr32(h + 8, d->remote_dlc_id);  /* Remote DLC port ID */
    h[14] = msg_type;
    h[15] = flow_ctrl;              /* Flow control byte */
    h[16] = 0x40u;                  /* Protocol ID (RFC 1795) */
    h[17] = 0x20u;                  /* Header number */
    memcpy(h + 38, d->remote_mac, 6);
    memcpy(h + 44, d->local_mac, 6);
    h[50] = d->remote_sap;
    h[51] = d->local_sap;
    wr32(h + 56, 0x01u);            /* Origin transport ID */
    wr32(h + 60, d->local_dlc_id);  /* Origin DLC port ID */
}

void dlsw_init(dlsw_t *d, uint8_t version, const uint8_t local_mac[6],
               const uint8_t remote_mac[6], uint8_t lsap, uint8_t rsap,
               dlsw_tx_fn tx_fn, void *tx_ctx)
{
    memset(d, 0, sizeof(*d));
    d->version      = version ? version : DLSW_VER_INFO;
    memcpy(d->local_mac, local_mac, 6);
    memcpy(d->remote_mac, remote_mac, 6);
    d->local_sap    = lsap;
    d->remote_sap   = rsap;
    d->local_dlc_id = 0x00005250u;
    d->tx_window    = 8u;
    d->rx_window    = 8u;
    d->tx_fn        = tx_fn;
    d->tx_ctx       = tx_ctx;
}

int dlsw_send_cap_exchange(dlsw_t *d)
{
    uint8_t msg[DLSW_HDR_CTRL + 16];
    uint8_t *cv = msg + DLSW_HDR_CTRL;
    if (!d->tx_fn) return -1;
    /* Minimal RFC 1795 capabilities vectors: version (0x81), initial pacing (0x82), SAP list (0x86) */
    cv[0] = 4; cv[1] = 0x81u; cv[2] = 0x01u; cv[3] = 0x00u; /* Ver 1.0 */
    cv[4] = 4; cv[5] = 0x82u; cv[6] = 0x00u; cv[7] = d->rx_window;
    cv[8] = 4; cv[9] = 0x86u; cv[10] = 0xFFu; cv[11] = 0xFFu; /* SAP bitmap */
    build_ctrl_hdr(d, msg, SSP_CAP_EXCHANGE, 12u, 0u);
    d->state = DLSW_CAP_SENT;
    return d->tx_fn(d->tx_ctx, msg, DLSW_HDR_CTRL + 12u);
}

int dlsw_send_canureach(dlsw_t *d)
{
    uint8_t msg[DLSW_HDR_CTRL];
    if (!d->tx_fn) return -1;
    build_ctrl_hdr(d, msg, SSP_CANUREACH_EX, 0u, 0u);
    d->state = DLSW_RESOLVING;
    return d->tx_fn(d->tx_ctx, msg, DLSW_HDR_CTRL);
}

int dlsw_send_xid(dlsw_t *d, const uint8_t *xid, uint16_t len)
{
    uint8_t msg[DLSW_HDR_CTRL + 520];
    if (!d->tx_fn || len > 520u) return -1;
    build_ctrl_hdr(d, msg, SSP_XIDFRAME, len, 0u);
    if (len > 0u) memcpy(msg + DLSW_HDR_CTRL, xid, len);
    return d->tx_fn(d->tx_ctx, msg, (uint16_t)(DLSW_HDR_CTRL + len));
}

int dlsw_send_contact(dlsw_t *d)
{
    uint8_t msg[DLSW_HDR_CTRL];
    if (!d->tx_fn) return -1;
    build_ctrl_hdr(d, msg, SSP_CONTACT, 0u, 0u);
    return d->tx_fn(d->tx_ctx, msg, DLSW_HDR_CTRL);
}

int dlsw_send_info(dlsw_t *d, const uint8_t *data, uint16_t len)
{
    uint8_t msg[DLSW_HDR_CTRL + 2060];
    if (!d->tx_fn || len > 2060u) return -1;
    if (d->tx_window == 0u) return -2; /* paused by IFCM */
    build_ctrl_hdr(d, msg, SSP_INFOFRAME, len, 0u);
    if (len > 0u) memcpy(msg + DLSW_HDR_CTRL, data, len);
    d->tx_window--;
    return d->tx_fn(d->tx_ctx, msg, (uint16_t)(DLSW_HDR_CTRL + len));
}

int dlsw_send_halt(dlsw_t *d)
{
    uint8_t msg[DLSW_HDR_CTRL];
    if (!d->tx_fn) return -1;
    build_ctrl_hdr(d, msg, SSP_HALT_DL, 0u, 0u);
    return d->tx_fn(d->tx_ctx, msg, DLSW_HDR_CTRL);
}

int dlsw_send_keepalive(dlsw_t *d)
{
    uint8_t msg[DLSW_HDR_CTRL];
    if (!d->tx_fn) return -1;
    build_ctrl_hdr(d, msg, SSP_KEEPALIVE, 0u, 0u);
    return d->tx_fn(d->tx_ctx, msg, DLSW_HDR_CTRL);
}

void dlsw_rx(dlsw_t *d, const uint8_t *msg, uint16_t len)
{
    uint8_t hdr_len, msg_type, flow;
    uint16_t pay_len;
    const uint8_t *pay;
    if (len < 16u) return;
    hdr_len  = msg[1];
    if (hdr_len < 16u || hdr_len > len) return;
    pay_len  = rd16(msg + 2);
    msg_type = msg[14];
    flow     = msg[15];
    pay      = msg + hdr_len;
    if ((uint32_t)hdr_len + pay_len > len) pay_len = (uint16_t)(len - hdr_len);

    if (hdr_len >= DLSW_HDR_CTRL) {
        uint32_t orig_dlc = rd32(msg + 60);
        if (orig_dlc != 0u) d->remote_dlc_id = orig_dlc;
    }

    switch (msg_type) {
        case SSP_CAP_EXCHANGE:
            d->peer_cap_ok = 1u;
            if (d->state == DLSW_IDLE && d->tx_fn) {
                (void)dlsw_send_cap_exchange(d);
            }
            break;
        case SSP_CANUREACH_EX:
            /* Passive responder: answer ICANREACH_EX */
            if (d->tx_fn) {
                uint8_t rep[DLSW_HDR_CTRL];
                build_ctrl_hdr(d, rep, SSP_ICANREACH_EX, 0u, 0u);
                (void)d->tx_fn(d->tx_ctx, rep, DLSW_HDR_CTRL);
            }
            break;
        case SSP_ICANREACH_EX:
            d->state = DLSW_CIRCUIT_EST;
            if (d->tx_fn) {
                uint8_t rep[DLSW_HDR_CTRL];
                build_ctrl_hdr(d, rep, SSP_REACH_ACK, 0u, 0u);
                (void)d->tx_fn(d->tx_ctx, rep, DLSW_HDR_CTRL);
            }
            break;
        case SSP_REACH_ACK:
            d->state = DLSW_CIRCUIT_EST;
            break;
        case SSP_XIDFRAME:
            if (d->xid_cb) d->xid_cb(d->cb_ctx, pay, pay_len);
            break;
        case SSP_CONTACT:
            d->state = DLSW_CONTACTED;
            if (d->tx_fn) {
                uint8_t rep[DLSW_HDR_CTRL];
                build_ctrl_hdr(d, rep, SSP_CONTACTED, 0u, 0u);
                (void)d->tx_fn(d->tx_ctx, rep, DLSW_HDR_CTRL);
            }
            if (d->state_cb) d->state_cb(d->cb_ctx, 1u);
            break;
        case SSP_CONTACTED:
            d->state = DLSW_CONTACTED;
            if (d->state_cb) d->state_cb(d->cb_ctx, 1u);
            break;
        case SSP_INFOFRAME:
            if (flow & 0x80u) d->tx_window = (uint8_t)(d->tx_window + 4u);
            if (d->info_cb && pay_len > 0u) d->info_cb(d->cb_ctx, pay, pay_len);
            break;
        case SSP_IFCM:
            if (flow & 0x80u) {
                d->tx_window = (uint8_t)(d->tx_window + ((flow & 0x1Fu) ? (flow & 0x1Fu) : 4u));
            }
            break;
        case SSP_HALT_DL:
            d->state = DLSW_IDLE;
            if (d->tx_fn) {
                uint8_t rep[DLSW_HDR_CTRL];
                build_ctrl_hdr(d, rep, SSP_DL_HALTED, 0u, 0u);
                (void)d->tx_fn(d->tx_ctx, rep, DLSW_HDR_CTRL);
            }
            if (d->state_cb) d->state_cb(d->cb_ctx, 0u);
            break;
        case SSP_DL_HALTED:
            d->state = DLSW_IDLE;
            if (d->state_cb) d->state_cb(d->cb_ctx, 0u);
            break;
        case SSP_KEEPALIVE:
            d->keepalive_rx++;
            break;
        default:
            break;
    }
}
