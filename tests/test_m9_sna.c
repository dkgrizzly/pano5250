/* SPDX-License-Identifier: MIT */
/* Pano5250 — End-to-end M9 SNA controller test over BOTH DLSw and Raw LLC2 */

#include <stdio.h>
#include <string.h>
#include "pano5250_sna.h"
#include "pano5250_dlsw.h"
#include "pano5250_llc2.h"

static int fails = 0;
static uint8_t last_fid2[1024];
static uint16_t last_fid2_len = 0;
static uint8_t print_out[256];
static uint16_t print_len = 0;

static dlsw_t g_dls_ctrl, g_dls_host;
static llc2_t g_llc_ctrl, g_llc_host;

static void check(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        fails++;
    }
}

static int cap_print(void *ctx, const uint8_t *d, uint16_t l)
{
    (void)ctx;
    memcpy(print_out + print_len, d, l);
    print_len = (uint16_t)(print_len + l);
    return 0;
}

static void host_on_info(void *ctx, const uint8_t *d, uint16_t l)
{
    (void)ctx;
    memcpy(last_fid2, d, l);
    last_fid2_len = l;
}

/* DLSw wiring */
static int dls_c2h(void *ctx, const uint8_t *p, uint16_t l) { (void)ctx; dlsw_rx(&g_dls_host, p, l); return 0; }
static int dls_h2c(void *ctx, const uint8_t *p, uint16_t l) { (void)ctx; dlsw_rx(&g_dls_ctrl, p, l); return 0; }
static int sna_tx_via_dlsw(void *ctx, const uint8_t *f, uint16_t l) { (void)ctx; return dlsw_send_info(&g_dls_ctrl, f, l); }
static void dlsw_to_sna(void *ctx, const uint8_t *f, uint16_t l) { sna_rx_fid2((sna_ctrl_t *)ctx, f, l); }

/* Raw LLC2 wiring */
static int llc_c2h(void *ctx, const uint8_t *p, uint16_t l) { (void)ctx; llc2_rx(&g_llc_host, p, l); return 0; }
static int llc_h2c(void *ctx, const uint8_t *p, uint16_t l) { (void)ctx; llc2_rx(&g_llc_ctrl, p, l); return 0; }
static int sna_tx_via_llc2(void *ctx, const uint8_t *f, uint16_t l) { (void)ctx; return llc2_send_i(&g_llc_ctrl, f, l); }
static void llc2_to_sna(void *ctx, const uint8_t *f, uint16_t l) { sna_rx_fid2((sna_ctrl_t *)ctx, f, l); }

static void build_fid2(uint8_t *out, uint8_t daf, uint8_t oaf, uint8_t rh0, uint8_t rh1, uint8_t rh2,
                       const uint8_t *ru, uint16_t ru_len)
{
    out[0] = 0x2Cu; out[1] = 0x00u; out[2] = daf; out[3] = oaf;
    out[4] = 0x00u; out[5] = 0x01u; out[6] = rh0; out[7] = rh1; out[8] = rh2;
    if (ru_len > 0u) memcpy(out + 9, ru, ru_len);
}

static void run_sna_session(const char *tag, uint8_t use_dlsw, uint8_t pu_type)
{
    ds5250_t ds;
    scs_printer_t pr;
    sna_ctrl_t sna;
    uint8_t xid[64], pkt[128], mdt[32];
    uint16_t xlen, mlen;

    const uint8_t mac_c[6] = {0x02,0x52,0x50,0x00,0x00,0x01};
    const uint8_t mac_h[6] = {0x02,0x52,0x50,0x00,0x00,0x02};

    print_len = 0;
    ds5250_init(&ds, DS_MODEL_3488, CP_037);
    scs_print_init(&pr, CP_037, PRINT_MODE_RAW_9100, NULL, cap_print, NULL);
    sna_init(&sna, pu_type, 0x056u, 0x00042u, 1033u, "PANO5250",
             &ds, &pr, use_dlsw ? sna_tx_via_dlsw : sna_tx_via_llc2, NULL);

    xlen = sna_build_xid(&sna, xid, sizeof(xid));
    check(tag, pu_type == 0 ? (xlen == 6 && xid[0] == 0x02u) : (xlen > 29 && xid[0] == 0x32u));

    if (use_dlsw) {
        dlsw_init(&g_dls_ctrl, DLSW_VER_V2, mac_c, mac_h, 0x04, 0x04, dls_c2h, NULL);
        dlsw_init(&g_dls_host, DLSW_VER_V2, mac_h, mac_c, 0x04, 0x04, dls_h2c, NULL);
        g_dls_ctrl.info_cb = dlsw_to_sna; g_dls_ctrl.cb_ctx = &sna;
        g_dls_host.info_cb = host_on_info;
        dlsw_send_cap_exchange(&g_dls_ctrl);
        dlsw_send_canureach(&g_dls_ctrl);
        dlsw_send_xid(&g_dls_ctrl, xid, xlen);
        dlsw_send_contact(&g_dls_ctrl);
    } else {
        llc2_init(&g_llc_ctrl, 0x04, 0x04, llc_c2h, NULL);
        llc2_init(&g_llc_host, 0x04, 0x04, llc_h2c, NULL);
        g_llc_ctrl.data_cb = llc2_to_sna; g_llc_ctrl.cb_ctx = &sna;
        g_llc_host.data_cb = host_on_info;
        llc2_send_xid(&g_llc_ctrl, xid, xlen, 0u);
        llc2_connect(&g_llc_ctrl);
    }

    /* Host sends ACTPU, ACTLU(7), ACTLU(1), BIND(LU7), SDT(LU7), BIND(LU1), SDT(LU1) */
    {
        uint8_t actpu[1] = {SNA_CMD_ACTPU};
        uint8_t actlu[1] = {SNA_CMD_ACTLU};
        uint8_t bind7[15]; memset(bind7, 0, sizeof(bind7)); bind7[0] = SNA_CMD_BIND; bind7[14] = SNA_LU_TYPE_7;
        uint8_t bind1[15]; memset(bind1, 0, sizeof(bind1)); bind1[0] = SNA_CMD_BIND; bind1[14] = SNA_LU_TYPE_1;
        uint8_t sdt[1]   = {SNA_CMD_SDT};
        uint8_t wtd[8]   = {0x04, 0x40, 0x04, 0x11, 0x20, 0x00, 0xC1, 0xC2}; /* "AB" */
        uint8_t scs[3]   = {0xD7, 0xD9, 0x15}; /* "PR\r\n" */

        #define HOST_SEND(daf, ru, rl, r0, r1, r2) do { \
            build_fid2(pkt, (daf), 0x00, (r0), (r1), (r2), (ru), (rl)); \
            if (use_dlsw) { g_dls_host.tx_window = 8; dlsw_send_info(&g_dls_host, pkt, (uint16_t)(9 + (rl))); } \
            else llc2_send_i(&g_llc_host, pkt, (uint16_t)(9 + (rl))); \
        } while (0)

        HOST_SEND(0x00, actpu, 1, 0x6B, 0x80, 0x00);
        HOST_SEND(0x02, actlu, 1, 0x6B, 0x80, 0x00);
        HOST_SEND(0x03, actlu, 1, 0x6B, 0x80, 0x00);
        HOST_SEND(0x02, bind7, 15, 0x6B, 0x80, 0x00);
        HOST_SEND(0x02, sdt,   1, 0x6B, 0x80, 0x00);
        HOST_SEND(0x03, bind1, 15, 0x6B, 0x80, 0x00);
        HOST_SEND(0x03, sdt,   1, 0x6B, 0x80, 0x00);
        check("PU/LU7/LU1 active", sna.pu_active && sna.lu7_bound && sna.lu7_sdt && sna.lu1_bound && sna.lu1_sdt);

        /* LU7 5250 sign-on WTD + outbound MDT */
        HOST_SEND(0x02, wtd, 8, 0x03, 0x80, RH_BB | RH_CD);
        check("LU7 WTD decoded", pano5250_ebcdic_to_glyph(CP_037, ds.ebcdic[0]) == 'A' &&
                                 pano5250_ebcdic_to_glyph(CP_037, ds.ebcdic[1]) == 'B');
        mlen = ds5250_build_mdt_reply(&ds, AID_ENTER, mdt, sizeof(mdt));
        last_fid2_len = 0;
        if (use_dlsw) g_dls_ctrl.tx_window = 8; /* simulate host IFCM credit */
        sna_send_lu7_data(&sna, mdt, mlen);
        check("LU7 MDT sent", last_fid2_len >= 12 && last_fid2[11] == AID_ENTER);

        /* LU1 SCS print job flushed on End Bracket */
        HOST_SEND(0x03, scs, 3, 0x03, 0x80, RH_BB | RH_EB);
        check("LU1 SCS printed", print_len == 4 && memcmp(print_out, "PR\r\n", 4) == 0);

        /* Clean DACTPU teardown */
        {
            uint8_t dactpu[1] = {SNA_CMD_DACTPU};
            HOST_SEND(0x00, dactpu, 1, 0x6B, 0x80, 0x00);
            check("DACTPU teardown", !sna.pu_active && !sna.lu7_bound && !sna.lu1_bound);
        }
        #undef HOST_SEND
    }
}

int main(void)
{
    run_sna_session("DLSw PU2.0 (5394 XID0)", 1, 0);
    run_sna_session("DLSw PU2.1 (5494 XID3)", 1, 1);
    run_sna_session("Raw LLC2 PU2.1 (5494 XID3)", 0, 1);
    printf("Pano5250 M9 SNA Controller test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
