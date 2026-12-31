/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room TN5250 / TN5250E protocol client */

#include "pano5250_mem.h"
#include "pano5250_tn5250.h"

static void send_iac_cmd(tn5250_client_t *c, uint8_t verb, uint8_t opt)
{
    uint8_t b[3];
    b[0] = TN_IAC; b[1] = verb; b[2] = opt;
    if (c->tx_fn) (void)c->tx_fn(c->tx_ctx, b, 3u);
}

static void send_ttype(tn5250_client_t *c)
{
    uint8_t b[40];
    uint16_t tlen = (uint16_t)strlen(c->term_type);
    if (tlen > 23u) tlen = 23u;
    b[0] = TN_IAC; b[1] = TN_SB; b[2] = OPT_TTYPE; b[3] = 0u; /* IS */
    memcpy(b + 4, c->term_type, tlen);
    b[4 + tlen] = TN_IAC;
    b[5 + tlen] = TN_SE;
    if (c->tx_fn) (void)c->tx_fn(c->tx_ctx, b, (uint16_t)(6u + tlen));
}

static void append_env_var(uint8_t *b, uint16_t *p, const char *k, const char *v)
{
    uint16_t kl = (uint16_t)strlen(k);
    uint16_t vl = (uint16_t)strlen(v);
    b[(*p)++] = 0u; /* VAR */
    memcpy(b + *p, k, kl); *p = (uint16_t)(*p + kl);
    b[(*p)++] = 1u; /* VALUE */
    memcpy(b + *p, v, vl); *p = (uint16_t)(*p + vl);
}

static void send_new_env(tn5250_client_t *c)
{
    uint8_t b[128];
    uint16_t p = 0u;
    b[p++] = TN_IAC; b[p++] = TN_SB; b[p++] = OPT_NEW_ENV; b[p++] = 0u; /* IS */
    if (c->devname[0] != '\0') {
        append_env_var(b, &p, "DEVNAME", c->devname);
    }
    append_env_var(b, &p, "KBDTYPE", "USB");
    append_env_var(b, &p, "CODEPAGE", c->codepage_ccsid == 273u ? "273" :
                                      c->codepage_ccsid == 285u ? "285" :
                                      c->codepage_ccsid == 297u ? "297" :
                                      c->codepage_ccsid == 500u ? "500" :
                                      c->codepage_ccsid == 1140u ? "1140" :
                                      c->codepage_ccsid == 1148u ? "1148" : "37");
    if (c->is_printer) {
        append_env_var(b, &p, "IBMMSGQNAME", "*LIBL/QSYSOPR");
    }
    b[p++] = TN_IAC; b[p++] = TN_SE;
    if (c->tx_fn) (void)c->tx_fn(c->tx_ctx, b, p);
}

void tn5250_init(tn5250_client_t *c, ds5250_t *ds, scs_printer_t *pr,
                 const char *devname, const char *term_type,
                 uint16_t ccsid, tn5250_tx_fn tx_fn, void *tx_ctx)
{
    memset(c, 0, sizeof(*c));
    c->ds             = ds;
    c->pr             = pr;
    c->is_printer     = (uint8_t)(pr != NULL && ds == NULL);
    c->codepage_ccsid = ccsid;
    c->tx_fn          = tx_fn;
    c->tx_ctx         = tx_ctx;
    if (devname) strncpy(c->devname, devname, sizeof(c->devname) - 1u);
    if (term_type) strncpy(c->term_type, term_type, sizeof(c->term_type) - 1u);
    else strncpy(c->term_type, c->is_printer ? "IBM-3812-1" : "IBM-3477-FC", sizeof(c->term_type) - 1u);
}

#ifndef TN5250_TX_BUF_SIZE
#define TN5250_TX_BUF_SIZE 1050
#endif

int tn5250_send_gds(tn5250_client_t *c, uint8_t opcode,
                    const uint8_t *payload, uint16_t pay_len)
{
    uint8_t pkt[TN5250_TX_BUF_SIZE];
    uint16_t rec_len = (uint16_t)(10u + pay_len);
    uint16_t p = 0u, i;
    if (!c->tx_fn || rec_len > (uint16_t)(TN5250_TX_BUF_SIZE - 50u)) return -1;

    /* 10-byte TN5250E GDS header */
    pkt[p++] = (uint8_t)(rec_len >> 8);
    pkt[p++] = (uint8_t)(rec_len & 0xFFu);
    pkt[p++] = 0x12u; pkt[p++] = 0xA0u; /* Record type: GDS */
    pkt[p++] = 0x00u; pkt[p++] = 0x00u; /* Reserved */
    pkt[p++] = 0x04u;                   /* Variable header len */
    pkt[p++] = 0x00u; pkt[p++] = 0x00u; /* Flags */
    pkt[p++] = opcode;                  /* 0x03=Put/Get, 0x01=Invite, etc. */

    for (i = 0u; i < pay_len; i++) {
        uint8_t b = payload[i];
        pkt[p++] = b;
        if (b == TN_IAC) pkt[p++] = TN_IAC; /* IAC escaping */
    }
    pkt[p++] = TN_IAC;
    pkt[p++] = TN_EOR;
    c->records_tx++;
    return c->tx_fn(c->tx_ctx, pkt, p);
}

static void handle_gds_record(tn5250_client_t *c)
{
    uint16_t rlen = c->rx_len;
    const uint8_t *rec = c->rx_record;
    c->rx_len = 0u;
    if (rlen < 10u) return;
    c->records_rx++;

    if (rec[2] == 0x12u && rec[3] == 0xA0u) {
        const uint8_t *body = rec + 10u;
        uint16_t blen = (uint16_t)(rlen - 10u);
        if (c->is_printer && c->pr) {
#ifndef TN5250_NO_PRINTER
            scs_print_feed(c->pr, body, blen);
#else
            (void)body;
            (void)blen;
#endif
        } else if (c->ds) {
            if (ds5250_process(c->ds, body, blen) == 1) {
                /* Send 5250 Query Reply */
                (void)tn5250_send_gds(c, 0x03u, c->ds->query_reply, c->ds->query_reply_len);
            }
        }
    }
}

void tn5250_rx(tn5250_client_t *c, const uint8_t *data, uint16_t len)
{
    uint16_t i;
    for (i = 0u; i < len; i++) {
        uint8_t b = data[i];
        if (c->in_iac) {
            c->in_iac = 0u;
            if (c->iac_cmd != 0u) {
                uint8_t cmd = c->iac_cmd;
                c->iac_cmd = 0u;
                if (cmd == TN_DO) {
                    if (b == OPT_BINARY || b == OPT_EOR || b == OPT_TTYPE || b == OPT_NEW_ENV) {
                        send_iac_cmd(c, TN_WILL, b);
                        if (b == OPT_EOR) c->eor_enabled = 1u;
                    } else if (b == OPT_TMARK) {
                        send_iac_cmd(c, TN_WILL, OPT_TMARK);
                    } else {
                        send_iac_cmd(c, TN_WONT, b);
                    }
                } else if (cmd == TN_WILL) {
                    if (b == OPT_BINARY || b == OPT_EOR) {
                        send_iac_cmd(c, TN_DO, b);
                    } else {
                        send_iac_cmd(c, TN_DONT, b);
                    }
                }
                continue;
            }
            if (b == TN_IAC) {
                if (c->rx_len < sizeof(c->rx_record)) c->rx_record[c->rx_len++] = TN_IAC;
            } else if (b == TN_DO || b == TN_DONT || b == TN_WILL || b == TN_WONT) {
                c->in_iac = 1u;
                c->iac_cmd = b;
            } else if (b == TN_SB) {
                c->in_sb = 1u;
                c->sb_len = 0u;
            } else if (b == TN_SE) {
                c->in_sb = 0u;
                if (c->sb_len >= 2u && c->sb_buf[0] == OPT_TTYPE && c->sb_buf[1] == 1u) {
                    send_ttype(c);
                } else if (c->sb_len >= 1u && c->sb_buf[0] == OPT_NEW_ENV) {
                    send_new_env(c);
                }
            } else if (b == TN_EOR) {
                handle_gds_record(c);
            }
        } else if (b == TN_IAC) {
            c->in_iac = 1u;
        } else if (c->in_sb) {
            if (c->sb_len < sizeof(c->sb_buf)) c->sb_buf[c->sb_len++] = b;
        } else {
            if (c->rx_len < sizeof(c->rx_record)) c->rx_record[c->rx_len++] = b;
        }
    }
}
