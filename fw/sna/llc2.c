/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room IEEE 802.2 LLC2 state machine (mod-128) */

#include "pano5250_mem.h"
#include "pano5250_llc2.h"

/* Unnumbered control bytes (without P/F bit 0x10) */
#define LLC_UI    0x03u
#define LLC_DISC  0x43u
#define LLC_UA    0x63u
#define LLC_SABME 0x6Fu
#define LLC_FRMR  0x87u
#define LLC_XID   0xAFu
#define LLC_TEST  0xE3u
#define LLC_DM    0x0Fu

/* Supervisory control byte 0 */
#define LLC_RR    0x01u
#define LLC_RNR   0x05u
#define LLC_REJ   0x09u

static int send_u(llc2_t *l, uint8_t ctrl, uint8_t cr_resp,
                  const uint8_t *info, uint16_t info_len)
{
    uint8_t pdu[520];
    if (!l->tx_fn || (uint32_t)3u + info_len > sizeof(pdu)) return -1;
    pdu[0] = l->remote_sap;
    pdu[1] = (uint8_t)(l->local_sap | (cr_resp ? 1u : 0u));
    pdu[2] = ctrl;
    if (info_len > 0u) memcpy(pdu + 3, info, info_len);
    return l->tx_fn(l->tx_ctx, pdu, (uint16_t)(3u + info_len));
}

static int send_s(llc2_t *l, uint8_t scmd, uint8_t nr, uint8_t cr_resp, uint8_t pf)
{
    uint8_t pdu[4];
    if (!l->tx_fn) return -1;
    pdu[0] = l->remote_sap;
    pdu[1] = (uint8_t)(l->local_sap | (cr_resp ? 1u : 0u));
    pdu[2] = scmd;
    pdu[3] = (uint8_t)(((nr & 0x7Fu) << 1) | (pf ? 1u : 0u));
    return l->tx_fn(l->tx_ctx, pdu, 4u);
}

static int send_i_frame_raw(llc2_t *l, uint8_t ns, uint8_t nr,
                            const uint8_t *data, uint16_t len)
{
    uint8_t pdu[520];
    if (!l->tx_fn || (uint32_t)4u + len > sizeof(pdu)) return -1;
    pdu[0] = l->remote_sap;
    pdu[1] = l->local_sap; /* command */
    pdu[2] = (uint8_t)((ns & 0x7Fu) << 1);
    pdu[3] = (uint8_t)((nr & 0x7Fu) << 1);
    if (len > 0u) memcpy(pdu + 4, data, len);
    return l->tx_fn(l->tx_ctx, pdu, (uint16_t)(4u + len));
}

void llc2_init(llc2_t *l, uint8_t local_sap, uint8_t remote_sap,
               llc2_tx_fn tx_fn, void *tx_ctx)
{
    memset(l, 0, sizeof(*l));
    l->state      = LLC2_DISCONNECTED;
    l->local_sap  = (uint8_t)(local_sap & 0xFEu);
    l->remote_sap = (uint8_t)(remote_sap & 0xFEu);
    l->window_k   = 7u;
    l->t1_ms      = 1000u;
    l->ti_ms      = 30000u;
    l->n2_max     = 5u;
    l->tx_fn      = tx_fn;
    l->tx_ctx     = tx_ctx;
}

int llc2_send_xid(llc2_t *l, const uint8_t *xid, uint16_t len, uint8_t is_resp)
{
    return send_u(l, (uint8_t)(LLC_XID | 0x10u), is_resp, xid, len);
}

int llc2_send_test(llc2_t *l, const uint8_t *data, uint16_t len, uint8_t is_resp)
{
    return send_u(l, (uint8_t)(LLC_TEST | 0x10u), is_resp, data, len);
}

int llc2_connect(llc2_t *l)
{
    l->state      = LLC2_WAIT_UA_SABME;
    l->vs         = 0u;
    l->vr         = 0u;
    l->va         = 0u;
    l->retries    = 0u;
    l->t1_elapsed = 0u;
    return send_u(l, (uint8_t)(LLC_SABME | 0x10u), 0u, NULL, 0u);
}

int llc2_disconnect(llc2_t *l)
{
    if (l->state == LLC2_DISCONNECTED) return 0;
    l->state      = LLC2_WAIT_UA_DISC;
    l->retries    = 0u;
    l->t1_elapsed = 0u;
    return send_u(l, (uint8_t)(LLC_DISC | 0x10u), 0u, NULL, 0u);
}

int llc2_send_i(llc2_t *l, const uint8_t *data, uint16_t len)
{
    uint8_t inflight;
    if (l->state != LLC2_CONNECTED) return -1;
    if (l->remote_busy) return -2;
    inflight = (uint8_t)((l->vs - l->va) & 0x7Fu);
    if (inflight >= l->window_k) return -3;
    if (len > sizeof(l->last_i_buf)) return -4;

    memcpy(l->last_i_buf, data, len);
    l->last_i_len   = len;
    l->last_i_valid = 1u;
    l->t1_elapsed   = 0u;
    {
        uint8_t ns = l->vs;
        l->vs = (uint8_t)((l->vs + 1u) & 0x7Fu);
        return send_i_frame_raw(l, ns, l->vr, data, len);
    }
}

void llc2_rx(llc2_t *l, const uint8_t *pdu, uint16_t len)
{
    uint8_t dsap, ssap, is_resp, c0;
    if (len < 3u) return;
    dsap    = (uint8_t)(pdu[0] & 0xFEu);
    ssap    = pdu[1];
    is_resp = (uint8_t)(ssap & 1u);
    c0      = pdu[2];
    if (dsap != l->local_sap) return;
    l->ti_elapsed = 0u;

    /* I-frame: bit 0 of ctrl0 == 0 (4-byte header) */
    if ((c0 & 1u) == 0u) {
        uint8_t ns, nr;
        if (len < 4u || l->state != LLC2_CONNECTED) return;
        ns = (uint8_t)((c0 >> 1) & 0x7Fu);
        nr = (uint8_t)((pdu[3] >> 1) & 0x7Fu);
        l->va = nr;
        if (ns == l->vr) {
            l->vr = (uint8_t)((l->vr + 1u) & 0x7Fu);
            l->rej_sent = 0u;
            if (l->data_cb && len > 4u) {
                l->data_cb(l->cb_ctx, pdu + 4, (uint16_t)(len - 4u));
            }
            (void)send_s(l, LLC_RR, l->vr, 1u, 0u);
        } else if (!l->rej_sent) {
            l->rej_sent = 1u;
            (void)send_s(l, LLC_REJ, l->vr, 1u, 0u);
        }
        return;
    }

    /* Supervisory frame: bits [1:0] == 2'b01 (4-byte header) */
    if ((c0 & 3u) == 1u) {
        uint8_t nr;
        if (len < 4u) return;
        nr = (uint8_t)((pdu[3] >> 1) & 0x7Fu);
        l->va = nr;
        if (c0 == LLC_RR) {
            l->remote_busy = 0u;
            if (nr == l->vs) l->last_i_valid = 0u;
        } else if (c0 == LLC_RNR) {
            l->remote_busy = 1u;
        } else if (c0 == LLC_REJ) {
            l->rx_rej_count++;
            l->remote_busy = 0u;
            if (l->last_i_valid) {
                l->tx_retx_count++;
                (void)send_i_frame_raw(l, nr, l->vr, l->last_i_buf, l->last_i_len);
            }
        }
        return;
    }

    /* Unnumbered frame */
    {
        uint8_t u = (uint8_t)(c0 & 0xEFu);
        uint8_t pf = (uint8_t)(c0 & 0x10u);
        switch (u) {
            case LLC_XID:
                if (l->xid_cb) l->xid_cb(l->cb_ctx, pdu + 3, (uint16_t)(len - 3u), is_resp);
                break;
            case LLC_TEST:
                if (!is_resp) (void)llc2_send_test(l, pdu + 3, (uint16_t)(len - 3u), 1u);
                break;
            case LLC_SABME:
                l->state       = LLC2_CONNECTED;
                l->vs          = 0u;
                l->vr          = 0u;
                l->va          = 0u;
                l->remote_busy = 0u;
                (void)send_u(l, (uint8_t)(LLC_UA | pf), 1u, NULL, 0u);
                if (l->event_cb) l->event_cb(l->cb_ctx, 1u);
                break;
            case LLC_UA:
                if (l->state == LLC2_WAIT_UA_SABME) {
                    l->state = LLC2_CONNECTED;
                    if (l->event_cb) l->event_cb(l->cb_ctx, 1u);
                } else if (l->state == LLC2_WAIT_UA_DISC) {
                    l->state = LLC2_DISCONNECTED;
                    if (l->event_cb) l->event_cb(l->cb_ctx, 0u);
                }
                break;
            case LLC_DISC:
                l->state = LLC2_DISCONNECTED;
                (void)send_u(l, (uint8_t)(LLC_UA | pf), 1u, NULL, 0u);
                if (l->event_cb) l->event_cb(l->cb_ctx, 0u);
                break;
            case LLC_DM:
                l->state = LLC2_DISCONNECTED;
                if (l->event_cb) l->event_cb(l->cb_ctx, 0u);
                break;
            default:
                break;
        }
    }
}

void llc2_tick(llc2_t *l, uint32_t delta_ms)
{
    if (l->state == LLC2_WAIT_UA_SABME || l->state == LLC2_WAIT_UA_DISC) {
        l->t1_elapsed += delta_ms;
        if (l->t1_elapsed >= l->t1_ms) {
            l->t1_elapsed = 0u;
            if (++l->retries >= l->n2_max) {
                l->state = LLC2_DISCONNECTED;
                if (l->event_cb) l->event_cb(l->cb_ctx, 0u);
            } else if (l->state == LLC2_WAIT_UA_SABME) {
                (void)send_u(l, (uint8_t)(LLC_SABME | 0x10u), 0u, NULL, 0u);
            } else {
                (void)send_u(l, (uint8_t)(LLC_DISC | 0x10u), 0u, NULL, 0u);
            }
        }
    } else if (l->state == LLC2_CONNECTED) {
        l->ti_elapsed += delta_ms;
        if (l->ti_elapsed >= l->ti_ms) {
            l->ti_elapsed = 0u;
            (void)send_s(l, LLC_RR, l->vr, 0u, 1u); /* Poll */
        }
    }
}
