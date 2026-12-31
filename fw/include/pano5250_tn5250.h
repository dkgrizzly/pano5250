/* SPDX-License-Identifier: MIT */
/* Pano5250 — TN5250 / TN5250E Client (RFC 1205 / RFC 2877 / RFC 4777) */

#ifndef PANO5250_TN5250_H
#define PANO5250_TN5250_H

#include <stdint.h>
#include "pano5250_ds5250.h"
#include "pano5250_print.h"

typedef int (*tn5250_tx_fn)(void *ctx, const uint8_t *data, uint16_t len);

/* Telnet bytes */
#define TN_IAC  0xFFu
#define TN_DONT 0xFEu
#define TN_DO   0xFDu
#define TN_WONT 0xFCu
#define TN_WILL 0xFBu
#define TN_SB   0xFAu
#define TN_SE   0xF0u
#define TN_EOR  0xEFu

/* Options */
#define OPT_BINARY  0u
#define OPT_TMARK   6u
#define OPT_TTYPE   24u
#define OPT_EOR     25u
#define OPT_NEW_ENV 39u

#ifndef TN5250_RX_RECORD_SIZE
#define TN5250_RX_RECORD_SIZE 2048
#endif

typedef struct {
    ds5250_t      *ds;
    scs_printer_t *pr;
    uint8_t        is_printer;
    char           devname[12];
    char           term_type[24];
    uint16_t       codepage_ccsid;
    uint8_t        eor_enabled;
    uint8_t        rx_record[TN5250_RX_RECORD_SIZE];
    uint16_t       rx_len;
    uint8_t        in_iac;
    uint8_t        iac_cmd;
    uint8_t        in_sb;
    uint8_t        sb_buf[64];
    uint8_t        sb_len;
    tn5250_tx_fn   tx_fn;
    void          *tx_ctx;
    uint32_t       records_rx;
    uint32_t       records_tx;
} tn5250_client_t;

void tn5250_init(tn5250_client_t *c, ds5250_t *ds, scs_printer_t *pr,
                 const char *devname, const char *term_type,
                 uint16_t ccsid, tn5250_tx_fn tx_fn, void *tx_ctx);
void tn5250_rx(tn5250_client_t *c, const uint8_t *data, uint16_t len);
int tn5250_send_gds(tn5250_client_t *c, uint8_t opcode,
                    const uint8_t *payload, uint16_t pay_len);

#endif /* PANO5250_TN5250_H */
