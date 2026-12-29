/* SPDX-License-Identifier: MIT */
/* Pano5250 — Host integration test for M6 TN5250E & SCS LPR/TCP-9100 printer */

#include <stdio.h>
#include <string.h>
#include "pano5250_tn5250.h"

static int fails = 0;
static uint8_t tx_buf[1024];
static uint16_t tx_len = 0;

static int cap_tx(void *ctx, const uint8_t *data, uint16_t len)
{
    (void)ctx;
    if ((uint32_t)tx_len + len <= sizeof(tx_buf)) {
        memcpy(tx_buf + tx_len, data, len);
        tx_len = (uint16_t)(tx_len + len);
    }
    return 0;
}

static void check(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        fails++;
    }
}

int main(void)
{
    ds5250_t ds;
    tn5250_client_t tn;
    scs_printer_t pr;
    uint8_t zero = 0x00u;

    /* 1. TN5250E display negotiation & GDS sign-on record */
    ds5250_init(&ds, DS_MODEL_3477_FC, CP_037);
    tx_len = 0;
    tn5250_init(&tn, &ds, NULL, "QPADEV0001", "IBM-3477-FC", 37, cap_tx, NULL);

    {
        const uint8_t server_neg[] = {
            TN_IAC, TN_DO, OPT_NEW_ENV,
            TN_IAC, TN_SB, OPT_NEW_ENV, 1, TN_IAC, TN_SE,
            TN_IAC, TN_DO, OPT_TTYPE,
            TN_IAC, TN_SB, OPT_TTYPE, 1, TN_IAC, TN_SE,
            TN_IAC, TN_DO, OPT_EOR,
            TN_IAC, TN_DO, OPT_BINARY
        };
        tn5250_rx(&tn, server_neg, (uint16_t)sizeof(server_neg));
        check("EOR negotiated", tn.eor_enabled == 1u);
        check("tx contains DEVNAME", memchr(tx_buf, 'Q', tx_len) != NULL);
    }

    /* Send GDS WTD with "HI" */
    {
        const uint8_t gds_wtd[] = {
            0x00, 0x10, 0x12, 0xA0, 0x00, 0x00, 0x04, 0x00, 0x00, 0x03,
            0x04, 0x40, 0x04, 0x11, 0x20, 0x00, 0xC8, 0xC9,
            TN_IAC, TN_EOR
        };
        tn5250_rx(&tn, gds_wtd, (uint16_t)sizeof(gds_wtd));
        check("GDS record received", tn.records_rx == 1u);
        check("screen 'HI' decoded",
              pano5250_ebcdic_to_glyph(CP_037, ds.ebcdic[0]) == 'H' &&
              pano5250_ebcdic_to_glyph(CP_037, ds.ebcdic[1]) == 'I');
    }

    /* Send outbound GDS MDT reply */
    {
        uint8_t rep[16];
        uint16_t rlen = ds5250_build_mdt_reply(&ds, AID_ENTER, rep, sizeof(rep));
        tx_len = 0;
        tn5250_send_gds(&tn, 0x03u, rep, rlen);
        check("outbound GDS framed", tx_len >= 15 && tx_buf[tx_len - 2] == TN_IAC && tx_buf[tx_len - 1] == TN_EOR);
    }

    /* 2. IBM-3812-1 SCS printer -> RFC 1179 LPR (515) */
    tx_len = 0;
    scs_print_init(&pr, CP_037, PRINT_MODE_LPR_515, "as400q", cap_tx, NULL);
    {
        const uint8_t scs_job[] = { 0xC8, 0xC9, 0x15, 0xF1, 0x0C }; /* "HI\r\n1\f" */
        scs_print_feed(&pr, scs_job, (uint16_t)sizeof(scs_job));
        check("SCS decoded", pr.text_len == 6 && memcmp(pr.text_buf, "HI\r\n1\f", 6) == 0);
        scs_print_flush_job(&pr);
        check("LPR queue cmd", tx_buf[0] == 0x02u && pr.lpr_state == LPR_WAIT_QUEUE_ACK);
        scs_print_lpr_on_rx(&pr, &zero, 1); /* queue ack -> ctrl cmd */
        scs_print_lpr_on_rx(&pr, &zero, 1); /* ctrl cmd ack -> ctrl data */
        scs_print_lpr_on_rx(&pr, &zero, 1); /* ctrl ack -> data cmd */
        scs_print_lpr_on_rx(&pr, &zero, 1); /* data cmd ack -> data */
        scs_print_lpr_on_rx(&pr, &zero, 1); /* data ack -> DONE */
        check("LPR job complete", pr.lpr_state == LPR_DONE && pr.jobs_sent == 1u);
    }

    /* 3. SCS printer -> raw TCP 9100 */
    tx_len = 0;
    scs_print_init(&pr, CP_037, PRINT_MODE_RAW_9100, NULL, cap_tx, NULL);
    {
        const uint8_t scs2[] = { 0xD6, 0xD2, 0x15 }; /* "OK\r\n" */
        scs_print_feed(&pr, scs2, (uint16_t)sizeof(scs2));
        scs_print_flush_job(&pr);
        check("Raw 9100 streamed", tx_len == 4 && memcmp(tx_buf, "OK\r\n", 4) == 0 && pr.jobs_sent == 1u);
    }

    printf("Pano5250 M6 TN5250E & Printer test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
