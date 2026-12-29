/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room IBM 5394/5494 SNA Controller API (PU 2.0/2.1, LU 7/1/4) */

#ifndef PANO5250_SNA_H
#define PANO5250_SNA_H

#include <stdint.h>
#include "pano5250_ds5250.h"
#include "pano5250_print.h"

typedef int (*sna_tx_fn)(void *ctx, const uint8_t *fid2, uint16_t len);

/* SNA Request/Response Unit commands */
#define SNA_CMD_ACTPU   0x11u
#define SNA_CMD_DACTPU  0x12u
#define SNA_CMD_ACTLU   0x0Du
#define SNA_CMD_DACTLU  0x0Eu
#define SNA_CMD_BIND    0x31u
#define SNA_CMD_UNBIND  0x32u
#define SNA_CMD_SDT     0xA0u
#define SNA_CMD_CLEAR   0xA1u

/* LU types */
#define SNA_LU_TYPE_7   0x07u
#define SNA_LU_TYPE_1   0x01u
#define SNA_LU_TYPE_4   0x04u

/* RH flags */
#define RH_REQ_RRI      0x80u /* 0=Request, 1=Response */
#define RH_BB           0x80u /* rh[2]: Begin Bracket */
#define RH_EB           0x40u /* rh[2]: End Bracket */
#define RH_CD           0x20u /* rh[2]: Change Direction */
#define RH_DR1          0x80u /* rh[1]: Definite Response 1 */

typedef struct {
    uint8_t        pu_type;        /* 0=PU 2.0 (XID0 / 5394), 1=PU 2.1 (XID3 / 5494) */
    uint8_t        active_init;    /* 0=passive host-init, 1=active outbound */
    uint16_t       idblk;          /* 12-bit */
    uint32_t       idnum;          /* 20-bit */
    uint16_t       max_btu;        /* 521 / 1033 / 2057 */
    char           cp_name[10];
    uint8_t        pu_active;
    uint8_t        lu7_active;
    uint8_t        lu7_bound;
    uint8_t        lu7_sdt;
    uint8_t        lu7_addr;       /* default 0x02 */
    uint8_t        lu1_active;
    uint8_t        lu1_bound;
    uint8_t        lu1_sdt;
    uint8_t        lu1_addr;       /* default 0x03 */
    uint16_t       seq_out;
    uint8_t        in_bracket;
    uint8_t        we_have_cd;
    ds5250_t      *ds;
    scs_printer_t *pr;
    sna_tx_fn      tx_fn;
    void          *tx_ctx;
    uint32_t       xid_rx_count;
    uint32_t       ru_rx_count;
} sna_ctrl_t;

void sna_init(sna_ctrl_t *s, uint8_t pu_type, uint16_t idblk, uint32_t idnum,
              uint16_t max_btu, const char *cp_name,
              ds5250_t *ds, scs_printer_t *pr,
              sna_tx_fn tx_fn, void *tx_ctx);
uint16_t sna_build_xid(const sna_ctrl_t *s, uint8_t *out, uint16_t max_len);
void sna_on_xid(sna_ctrl_t *s, const uint8_t *xid, uint16_t len);
void sna_rx_fid2(sna_ctrl_t *s, const uint8_t *fid2, uint16_t len);
int sna_send_lu7_data(sna_ctrl_t *s, const uint8_t *data, uint16_t len);

#endif /* PANO5250_SNA_H */
