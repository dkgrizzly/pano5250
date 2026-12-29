/* SPDX-License-Identifier: MIT */
/* Pano5250 — Host unit tests for M8 IEEE 802.2 LLC2 & DLSw v1/v2 */

#include <stdio.h>
#include <string.h>
#include "pano5250_llc2.h"
#include "pano5250_dlsw.h"

static int fails = 0;
static llc2_t *g_llc_a = NULL, *g_llc_b = NULL;
static dlsw_t *g_dls_a = NULL, *g_dls_b = NULL;
static uint8_t got_data[64];
static uint16_t got_len = 0;

static void check(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        fails++;
    }
}

static int llc_tx_a_to_b(void *ctx, const uint8_t *p, uint16_t l) { (void)ctx; llc2_rx(g_llc_b, p, l); return 0; }
static int llc_tx_drop(void *ctx, const uint8_t *p, uint16_t l) { (void)ctx; (void)p; (void)l; return 0; }
static int llc_tx_b_to_a(void *ctx, const uint8_t *p, uint16_t l) { (void)ctx; llc2_rx(g_llc_a, p, l); return 0; }
static void on_data(void *ctx, const uint8_t *p, uint16_t l) { (void)ctx; memcpy(got_data, p, l); got_len = l; }

static int dls_tx_a_to_b(void *ctx, const uint8_t *p, uint16_t l) { (void)ctx; dlsw_rx(g_dls_b, p, l); return 0; }
static int dls_tx_b_to_a(void *ctx, const uint8_t *p, uint16_t l) { (void)ctx; dlsw_rx(g_dls_a, p, l); return 0; }

int main(void)
{
    /* 1. IEEE 802.2 LLC2 back-to-back link */
    {
        llc2_t a, b;
        uint8_t rnr[4] = {0x04, 0x05, 0x05, 0x02};
        uint8_t rr[4]  = {0x04, 0x05, 0x01, 0x02};
        uint8_t rej[4] = {0x04, 0x05, 0x09, 0x04}; /* REJ(N(R)=2) */
        g_llc_a = &a; g_llc_b = &b;
        llc2_init(&a, 0x04, 0x04, llc_tx_a_to_b, NULL);
        llc2_init(&b, 0x04, 0x04, llc_tx_b_to_a, NULL);
        b.data_cb = on_data;

        llc2_connect(&a);
        check("LLC2 connected", a.state == LLC2_CONNECTED && b.state == LLC2_CONNECTED);

        got_len = 0;
        llc2_send_i(&a, (const uint8_t *)"SNA!", 4);
        check("LLC2 I-frame delivered", got_len == 4 && memcmp(got_data, "SNA!", 4) == 0);

        /* RNR flow control pause & RR resume */
        llc2_rx(&a, rnr, 4);
        check("LLC2 RNR pauses TX", llc2_send_i(&a, (const uint8_t *)"X", 1) == -2);
        llc2_rx(&a, rr, 4);
        check("LLC2 RR resumes TX", llc2_send_i(&a, (const uint8_t *)"Y", 1) == 0);

        /* Drop frame 2 on wire, inject REJ(2), verify retransmit recovers */
        a.tx_fn = llc_tx_drop;
        check("LLC2 dropped send", llc2_send_i(&a, (const uint8_t *)"Z", 1) == 0);
        a.tx_fn = llc_tx_a_to_b;
        got_len = 0;
        llc2_rx(&a, rej, 4);
        check("LLC2 REJ retx", a.rx_rej_count == 1u && a.tx_retx_count == 1u && got_len == 1 && got_data[0] == 'Z');

        llc2_disconnect(&a);
        check("LLC2 disconnected", a.state == LLC2_DISCONNECTED && b.state == LLC2_DISCONNECTED);
    }

    /* 2. DLSw v1/v2 active & passive circuit */
    {
        dlsw_t a, b;
        const uint8_t mac_a[6] = {0x02,0x52,0x50,0x00,0x00,0x01};
        const uint8_t mac_b[6] = {0x02,0x52,0x50,0x00,0x00,0x02};
        g_dls_a = &a; g_dls_b = &b;
        dlsw_init(&a, DLSW_VER_V2, mac_a, mac_b, 0x04, 0x04, dls_tx_a_to_b, NULL);
        dlsw_init(&b, DLSW_VER_V2, mac_b, mac_a, 0x04, 0x04, dls_tx_b_to_a, NULL);
        b.info_cb = on_data;

        dlsw_send_cap_exchange(&a);
        check("DLSw CAP exchanged", a.peer_cap_ok == 1u && b.peer_cap_ok == 1u);

        dlsw_send_canureach(&a);
        check("DLSw circuit established", a.state == DLSW_CIRCUIT_EST && b.state == DLSW_CIRCUIT_EST);

        dlsw_send_contact(&a);
        check("DLSw contacted", a.state == DLSW_CONTACTED && b.state == DLSW_CONTACTED);

        got_len = 0;
        dlsw_send_info(&a, (const uint8_t *)"FID2", 4);
        check("DLSw INFOFRAME delivered", got_len == 4 && memcmp(got_data, "FID2", 4) == 0);

        dlsw_send_keepalive(&a);
        check("DLSw keepalive rx", b.keepalive_rx == 1u);

        /* IFCM pacing credit test */
        a.tx_window = 0u;
        check("DLSw window paused", dlsw_send_info(&a, (const uint8_t *)"Z", 1) == -2);
        {
            uint8_t ifcm[DLSW_HDR_CTRL];
            memset(ifcm, 0, sizeof(ifcm));
            ifcm[0] = DLSW_VER_V2; ifcm[1] = DLSW_HDR_CTRL;
            ifcm[14] = SSP_IFCM; ifcm[15] = 0x84u;
            dlsw_rx(&a, ifcm, sizeof(ifcm));
            check("DLSw IFCM credit granted", a.tx_window == 4u);
        }

        dlsw_send_halt(&a);
        check("DLSw halted", a.state == DLSW_IDLE && b.state == DLSW_IDLE);
    }

    printf("Pano5250 M8 LLC2 & DLSw test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
