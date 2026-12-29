/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room IBM 5394/5494 SNA controller (FID2, PU 2.0/2.1, LU 7/1/4) */

#include "pano5250_mem.h"
#include "pano5250_sna.h"

void sna_init(sna_ctrl_t *s, uint8_t pu_type, uint16_t idblk, uint32_t idnum,
              uint16_t max_btu, const char *cp_name,
              ds5250_t *ds, scs_printer_t *pr,
              sna_tx_fn tx_fn, void *tx_ctx)
{
    memset(s, 0, sizeof(*s));
    s->pu_type     = pu_type ? 1u : 0u;
    s->active_init = 1u;
    s->idblk       = (uint16_t)(idblk & 0x0FFFu);
    s->idnum       = idnum & 0x000FFFFFu;
    s->max_btu     = max_btu ? max_btu : 1033u;
    if (cp_name) strncpy(s->cp_name, cp_name, sizeof(s->cp_name) - 1u);
    else strncpy(s->cp_name, "PANO5250", sizeof(s->cp_name) - 1u);
    s->lu7_addr = 0x02u;
    s->lu1_addr = 0x03u;
    s->seq_out  = 1u;
    s->ds       = ds;
    s->pr       = pr;
    s->tx_fn    = tx_fn;
    s->tx_ctx   = tx_ctx;
}

uint16_t sna_build_xid(const sna_ctrl_t *s, uint8_t *out, uint16_t max_len)
{
    uint32_t id_word = ((uint32_t)(s->idblk & 0x0FFFu) << 20) | (s->idnum & 0x000FFFFFu);
    if (s->pu_type == 0u) {
        /* XID Format 0 (PU 2.0, 5394-style, 6 bytes) */
        if (max_len < 6u) return 0u;
        out[0] = 0x02u; /* Format 0, PU Type 2 */
        out[1] = 0x06u;
        out[2] = (uint8_t)(id_word >> 24);
        out[3] = (uint8_t)(id_word >> 16);
        out[4] = (uint8_t)(id_word >> 8);
        out[5] = (uint8_t)(id_word);
        return 6u;
    } else {
        /* XID Format 3 (PU 2.1, 5494-style, 29 bytes + optional CP name CV 0x0E) */
        uint16_t n = 29u;
        uint16_t cp_len = (uint16_t)strlen(s->cp_name);
        if (max_len < 29u + 3u + cp_len) return 0u;
        memset(out, 0, 29u);
        out[0] = 0x32u; /* Format 3, PU Type 2.1 */
        out[1] = (uint8_t)(29u + (cp_len ? (3u + cp_len) : 0u));
        out[2] = (uint8_t)(id_word >> 24);
        out[3] = (uint8_t)(id_word >> 16);
        out[4] = (uint8_t)(id_word >> 8);
        out[5] = (uint8_t)(id_word);
        /* Link station characteristics */
        out[8]  = 0x40u; /* PU 2.1 negotiable */
        out[16] = 0x01u; /* Role: negotiable */
        out[21] = (uint8_t)(s->max_btu >> 8);
        out[22] = (uint8_t)(s->max_btu & 0xFFu);
        out[23] = 0x01u; /* Profile */
        out[24] = 0x07u; /* Window size k=7 */
        if (cp_len > 0u) {
            uint16_t i;
            out[n++] = (uint8_t)(3u + cp_len);
            out[n++] = 0x0Eu; /* Control vector 0x0E: Network Name */
            out[n++] = 0xF4u; /* CP name type */
            for (i = 0u; i < cp_len; i++) {
                out[n++] = pano5250_glyph_to_ebcdic(CP_037, (uint8_t)s->cp_name[i]);
            }
        }
        return n;
    }
}

void sna_on_xid(sna_ctrl_t *s, const uint8_t *xid, uint16_t len)
{
    (void)xid; (void)len;
    s->xid_rx_count++;
}

static int send_fid2(sna_ctrl_t *s, uint8_t daf, uint8_t oaf, uint16_t snf,
                     uint8_t rh0, uint8_t rh1, uint8_t rh2,
                     const uint8_t *ru, uint16_t ru_len)
{
    uint8_t pkt[1050];
    if (!s->tx_fn || (uint32_t)9u + ru_len > sizeof(pkt)) return -1;
    /* FID2 TH (6 bytes) */
    pkt[0] = 0x2Cu; /* FID=2, MPF=whole segment */
    pkt[1] = 0x00u;
    pkt[2] = daf;
    pkt[3] = oaf;
    pkt[4] = (uint8_t)(snf >> 8);
    pkt[5] = (uint8_t)(snf & 0xFFu);
    /* RH (3 bytes) */
    pkt[6] = rh0;
    pkt[7] = rh1;
    pkt[8] = rh2;
    if (ru_len > 0u) memcpy(pkt + 9, ru, ru_len);
    return s->tx_fn(s->tx_ctx, pkt, (uint16_t)(9u + ru_len));
}

static int send_pos_rsp(sna_ctrl_t *s, uint8_t daf, uint8_t oaf, uint16_t snf,
                        uint8_t orig_rh0, uint8_t cmd)
{
    uint8_t ru[1];
    ru[0] = cmd;
    return send_fid2(s, daf, oaf, snf,
                     (uint8_t)(orig_rh0 | RH_REQ_RRI), 0x80u, 0x00u,
                     ru, 1u);
}

int sna_send_lu7_data(sna_ctrl_t *s, const uint8_t *data, uint16_t len)
{
    if (!s->lu7_bound || !s->lu7_sdt) return -1;
    return send_fid2(s, 0x00u, s->lu7_addr, s->seq_out++,
                     0x03u, RH_DR1, (uint8_t)(RH_EB | RH_CD), data, len);
}

void sna_rx_fid2(sna_ctrl_t *s, const uint8_t *fid2, uint16_t len)
{
    uint8_t daf, oaf, rh0, rh1, rh2;
    uint16_t snf, ru_len;
    const uint8_t *ru;

    if (len < 9u || (fid2[0] >> 4) != 2u) return;
    daf    = fid2[2];
    oaf    = fid2[3];
    snf    = (uint16_t)(((uint16_t)fid2[4] << 8) | fid2[5]);
    rh0    = fid2[6];
    rh1    = fid2[7];
    rh2    = fid2[8];
    ru     = fid2 + 9;
    ru_len = (uint16_t)(len - 9u);
    s->ru_rx_count++;

    if (rh0 & RH_REQ_RRI) return; /* Ignore responses */

    /* SSCP-PU & SSCP-LU management commands (FM data = 0, RU category = SC/NC) */
    if ((rh0 & 0x60u) != 0x00u && ru_len >= 1u) {
        uint8_t cmd = ru[0];
        switch (cmd) {
            case SNA_CMD_ACTPU:
                s->pu_active = 1u;
                (void)send_pos_rsp(s, oaf, daf, snf, rh0, cmd);
                return;
            case SNA_CMD_DACTPU:
                s->pu_active  = 0u;
                s->lu7_active = 0u; s->lu7_bound = 0u; s->lu7_sdt = 0u;
                s->lu1_active = 0u; s->lu1_bound = 0u; s->lu1_sdt = 0u;
                (void)send_pos_rsp(s, oaf, daf, snf, rh0, cmd);
                return;
            case SNA_CMD_ACTLU:
                if (daf == s->lu7_addr) s->lu7_active = 1u;
                else if (daf == s->lu1_addr) s->lu1_active = 1u;
                (void)send_pos_rsp(s, oaf, daf, snf, rh0, cmd);
                return;
            case SNA_CMD_DACTLU:
                if (daf == s->lu7_addr) { s->lu7_active = 0u; s->lu7_bound = 0u; s->lu7_sdt = 0u; }
                else if (daf == s->lu1_addr) { s->lu1_active = 0u; s->lu1_bound = 0u; s->lu1_sdt = 0u; }
                (void)send_pos_rsp(s, oaf, daf, snf, rh0, cmd);
                return;
            case SNA_CMD_BIND: {
                uint8_t lu_type = (ru_len >= 15u) ? ru[14] : SNA_LU_TYPE_7;
                if (daf == s->lu7_addr && lu_type == SNA_LU_TYPE_7) s->lu7_bound = 1u;
                else if (daf == s->lu1_addr && (lu_type == SNA_LU_TYPE_1 || lu_type == SNA_LU_TYPE_4)) {
                    s->lu1_bound = 1u;
                }
                (void)send_pos_rsp(s, oaf, daf, snf, rh0, cmd);
                return;
            }
            case SNA_CMD_UNBIND:
                if (daf == s->lu7_addr) { s->lu7_bound = 0u; s->lu7_sdt = 0u; }
                else if (daf == s->lu1_addr) { s->lu1_bound = 0u; s->lu1_sdt = 0u; }
                (void)send_pos_rsp(s, oaf, daf, snf, rh0, cmd);
                return;
            case SNA_CMD_SDT:
                if (daf == s->lu7_addr) s->lu7_sdt = 1u;
                else if (daf == s->lu1_addr) s->lu1_sdt = 1u;
                (void)send_pos_rsp(s, oaf, daf, snf, rh0, cmd);
                return;
            case SNA_CMD_CLEAR:
                if (daf == s->lu7_addr && s->ds) ds5250_clear_unit(s->ds, 0u);
                (void)send_pos_rsp(s, oaf, daf, snf, rh0, cmd);
                return;
            default:
                (void)send_pos_rsp(s, oaf, daf, snf, rh0, cmd);
                return;
        }
    }

    /* LU FM data traffic */
    if (rh2 & RH_BB) s->in_bracket = 1u;
    if (rh2 & RH_CD) s->we_have_cd = 1u;

    if (daf == s->lu7_addr && s->lu7_bound && s->lu7_sdt && s->ds) {
        if (ds5250_process(s->ds, ru, ru_len) == 1) {
            (void)sna_send_lu7_data(s, s->ds->query_reply, s->ds->query_reply_len);
        }
        if (rh1 & RH_DR1) {
            (void)send_fid2(s, oaf, daf, snf, (uint8_t)(rh0 | RH_REQ_RRI), 0x80u, 0x00u, NULL, 0u);
        }
    } else if (daf == s->lu1_addr && s->lu1_bound && s->lu1_sdt && s->pr) {
        scs_print_feed(s->pr, ru, ru_len);
        if (rh2 & RH_EB) {
            (void)scs_print_flush_job(s->pr);
        }
        if (rh1 & RH_DR1) {
            (void)send_fid2(s, oaf, daf, snf, (uint8_t)(rh0 | RH_REQ_RRI), 0x80u, 0x00u, NULL, 0u);
        }
    }

    if (rh2 & RH_EB) s->in_bracket = 0u;
}
