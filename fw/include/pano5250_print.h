/* SPDX-License-Identifier: MIT */
/* Pano5250 — SCS Printer Interpreter & LPR (RFC 1179) / Raw TCP 9100 Client */

#ifndef PANO5250_PRINT_H
#define PANO5250_PRINT_H

#include <stdint.h>
#include "pano5250_ebcdic.h"

typedef int (*print_tx_fn)(void *ctx, const uint8_t *data, uint16_t len);

typedef enum {
    PRINT_MODE_LPR_515 = 0,
    PRINT_MODE_RAW_9100 = 1
} print_mode_t;

typedef enum {
    LPR_IDLE = 0,
    LPR_WAIT_QUEUE_ACK,
    LPR_WAIT_CTRL_CMD_ACK,
    LPR_WAIT_CTRL_ACK,
    LPR_WAIT_DATA_CMD_ACK,
    LPR_WAIT_DATA_ACK,
    LPR_DONE,
    LPR_ERROR
} lpr_state_t;

typedef struct {
    pano5250_cp_t codepage;
    print_mode_t  mode;
    char          queue[16];
    uint8_t       col;
    uint8_t       line;
    uint8_t       text_buf[1024];
    uint16_t      text_len;
    lpr_state_t   lpr_state;
    print_tx_fn   tx_fn;
    void         *tx_ctx;
    uint32_t      jobs_sent;
} scs_printer_t;

void scs_print_init(scs_printer_t *pr, pano5250_cp_t cp, print_mode_t mode,
                    const char *queue, print_tx_fn tx_fn, void *tx_ctx);
void scs_print_feed(scs_printer_t *pr, const uint8_t *scs, uint16_t len);
int scs_print_flush_job(scs_printer_t *pr);
int scs_print_lpr_on_rx(scs_printer_t *pr, const uint8_t *data, uint16_t len);

#endif /* PANO5250_PRINT_H */
