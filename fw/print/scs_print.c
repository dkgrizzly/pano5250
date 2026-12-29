/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room SCS interpreter + RFC 1179 LPR / Raw TCP 9100 streamer */

#include "pano5250_mem.h"
#include "pano5250_print.h"

static void put_ch(scs_printer_t *pr, uint8_t ch)
{
    if (pr->text_len < sizeof(pr->text_buf)) {
        pr->text_buf[pr->text_len++] = ch;
    }
}

void scs_print_init(scs_printer_t *pr, pano5250_cp_t cp, print_mode_t mode,
                    const char *queue, print_tx_fn tx_fn, void *tx_ctx)
{
    memset(pr, 0, sizeof(*pr));
    pr->codepage = cp;
    pr->mode     = mode;
    if (queue) {
        strncpy(pr->queue, queue, sizeof(pr->queue) - 1u);
    } else {
        strncpy(pr->queue, "lp", sizeof(pr->queue) - 1u);
    }
    pr->tx_fn     = tx_fn;
    pr->tx_ctx    = tx_ctx;
    pr->lpr_state = LPR_IDLE;
}

void scs_print_feed(scs_printer_t *pr, const uint8_t *scs, uint16_t len)
{
    uint16_t i = 0u;
    while (i < len) {
        uint8_t b = scs[i++];
        switch (b) {
            case 0x15u: /* NL (New Line) */
                put_ch(pr, '\r');
                put_ch(pr, '\n');
                pr->col = 0u;
                pr->line++;
                break;
            case 0x0Du: /* CR */
                put_ch(pr, '\r');
                pr->col = 0u;
                break;
            case 0x25u: /* LF */
                put_ch(pr, '\n');
                pr->line++;
                break;
            case 0x0Cu: /* FF (Form Feed) */
                put_ch(pr, '\f');
                pr->col = 0u;
                pr->line = 0u;
                break;
            case 0x05u: /* HT */
                put_ch(pr, '\t');
                pr->col = (uint8_t)((pr->col + 8u) & ~7u);
                break;
            case 0x34u: /* PP (Presentation Position) */
                if (i + 2u <= len) {
                    uint8_t fn = scs[i++];
                    uint8_t arg = scs[i++];
                    if (fn == 0xC0u) { /* AHPP */
                        while (pr->col + 1u < arg) { put_ch(pr, ' '); pr->col++; }
                    } else if (fn == 0xC4u) { /* AVPP */
                        while (pr->line + 1u < arg) { put_ch(pr, '\n'); pr->line++; }
                    }
                }
                break;
            case 0x03u: /* TRN (Transparent) */
                if (i < len) {
                    uint8_t tlen = scs[i++];
                    uint8_t k;
                    for (k = 0u; k < tlen && i < len; k++) {
                        put_ch(pr, scs[i++]);
                    }
                }
                break;
            case 0x2Bu: /* Control sequence (SHF/SVF/SGEA/etc.) */
                if (i + 1u < len) {
                    uint8_t class_b = scs[i++];
                    uint8_t clen = scs[i++];
                    (void)class_b;
                    if (clen >= 2u && (uint32_t)i + (clen - 2u) <= len) {
                        i = (uint16_t)(i + (clen - 2u));
                    }
                }
                break;
            default:
                if (b >= 0x40u) {
                    put_ch(pr, pano5250_ebcdic_to_glyph(pr->codepage, b));
                    pr->col++;
                }
                break;
        }
    }
}

static uint16_t fmt_dec(char *out, uint32_t v)
{
    char tmp[12];
    uint16_t n = 0u, i;
    if (v == 0u) { out[0] = '0'; return 1u; }
    while (v > 0u) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    for (i = 0u; i < n; i++) out[i] = tmp[n - 1u - i];
    return n;
}

static int lpr_send_ctrl_header(scs_printer_t *pr)
{
    static const char cf[] = "Hpano5250\nPuser\nldfA001pano5250\n";
    uint8_t cmd[32];
    uint16_t n = 0u;
    cmd[n++] = 0x02u; /* Receive control file */
    n = (uint16_t)(n + fmt_dec((char *)cmd + n, (uint32_t)(sizeof(cf) - 1u)));
    memcpy(cmd + n, " cfA001pano5250\n", 16);
    n = (uint16_t)(n + 16u);
    pr->lpr_state = LPR_WAIT_CTRL_CMD_ACK;
    return pr->tx_fn(pr->tx_ctx, cmd, n);
}

int scs_print_flush_job(scs_printer_t *pr)
{
    if (!pr->tx_fn || pr->text_len == 0u) return 0;

    if (pr->mode == PRINT_MODE_RAW_9100) {
        int rc = pr->tx_fn(pr->tx_ctx, pr->text_buf, pr->text_len);
        if (rc == 0) {
            pr->text_len = 0u;
            pr->jobs_sent++;
        }
        return rc;
    }

    /* RFC 1179 LPR: 0x02 <queue> \n */
    {
        uint8_t cmd[32];
        uint16_t qlen = (uint16_t)strlen(pr->queue);
        if (qlen > 15u) qlen = 15u;
        cmd[0] = 0x02u;
        memcpy(cmd + 1, pr->queue, qlen);
        cmd[1 + qlen] = '\n';
        pr->lpr_state = LPR_WAIT_QUEUE_ACK;
        return pr->tx_fn(pr->tx_ctx, cmd, (uint16_t)(qlen + 2u));
    }
}

int scs_print_lpr_on_rx(scs_printer_t *pr, const uint8_t *data, uint16_t len)
{
    static const char cf[] = "Hpano5250\nPuser\nldfA001pano5250\n";
    uint8_t zero = 0x00u;
    if (!pr->tx_fn || len == 0u) return 0;
    if (data[0] != 0x00u) {
        pr->lpr_state = LPR_ERROR;
        return -1;
    }

    switch (pr->lpr_state) {
        case LPR_WAIT_QUEUE_ACK:
            return lpr_send_ctrl_header(pr);
        case LPR_WAIT_CTRL_CMD_ACK:
            pr->lpr_state = LPR_WAIT_CTRL_ACK;
            (void)pr->tx_fn(pr->tx_ctx, (const uint8_t *)cf, (uint16_t)(sizeof(cf) - 1u));
            return pr->tx_fn(pr->tx_ctx, &zero, 1u);
        case LPR_WAIT_CTRL_ACK: {
            uint8_t cmd[32];
            uint16_t n = 0u;
            cmd[n++] = 0x03u; /* Receive data file */
            n = (uint16_t)(n + fmt_dec((char *)cmd + n, pr->text_len));
            memcpy(cmd + n, " dfA001pano5250\n", 16);
            n = (uint16_t)(n + 16u);
            pr->lpr_state = LPR_WAIT_DATA_CMD_ACK;
            return pr->tx_fn(pr->tx_ctx, cmd, n);
        }
        case LPR_WAIT_DATA_CMD_ACK:
            pr->lpr_state = LPR_WAIT_DATA_ACK;
            (void)pr->tx_fn(pr->tx_ctx, pr->text_buf, pr->text_len);
            return pr->tx_fn(pr->tx_ctx, &zero, 1u);
        case LPR_WAIT_DATA_ACK:
            pr->lpr_state = LPR_DONE;
            pr->text_len = 0u;
            pr->jobs_sent++;
            return 1; /* complete */
        default:
            return 0;
    }
}
