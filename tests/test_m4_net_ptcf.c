/* SPDX-License-Identifier: MIT */
/* Pano5250 — Host unit tests for M4 PTCF flash config & bare-metal TCP/IPv4/L2 */

#include <stdio.h>
#include <string.h>
#include "pano5250_ptcf.h"
#include "pano5250_net.h"

static int fails = 0;
static uint8_t last_tx[1514];
static uint16_t last_tx_len = 0;
static uint8_t raw_l2_got[64];
static uint16_t raw_l2_len = 0;

static int capture_tx(void *ctx, const uint8_t *frame, uint16_t len)
{
    (void)ctx;
    memcpy(last_tx, frame, len);
    last_tx_len = len;
    return 0;
}

static void on_raw_l2(void *ctx, const uint8_t src[6], const uint8_t dst[6],
                      uint16_t len_field, const uint8_t *pay, uint16_t pay_len)
{
    (void)ctx; (void)src; (void)dst; (void)len_field;
    memcpy(raw_l2_got, pay, pay_len);
    raw_l2_len = pay_len;
}

int main(void)
{
    ptcf_config_t cfg, cfg2;
    uint8_t blob[sizeof(ptcf_config_t)];
    uint32_t sz;
    net_stack_t ns;
    const uint8_t my_mac[6]   = {0x02, 0x52, 0x50, 0x00, 0x00, 0x01};
    const uint8_t peer_mac[6] = {0x02, 0x52, 0x50, 0x00, 0x00, 0x02};
    const uint8_t my_ip[4]    = {10, 0, 0, 50};
    const uint8_t peer_ip[4]  = {10, 0, 0, 1};
    int s;

    /* 1. PTCF serialize/deserialize & corruption detection */
    ptcf_set_defaults(&cfg);
    cfg.palette = 2u;
    cfg.profiles[0].max_btu = 2057u;
    sz = ptcf_serialize(&cfg, blob, sizeof(blob));
    if (sz == 0u || ptcf_deserialize(&cfg2, blob, sz) != 0) {
        fprintf(stderr, "FAIL: PTCF round-trip\n");
        fails++;
    }
    if (cfg2.palette != 2u || cfg2.profiles[0].max_btu != 2057u) {
        fprintf(stderr, "FAIL: PTCF fields mismatch\n");
        fails++;
    }
    blob[12] ^= 0xFFu;
    if (ptcf_deserialize(&cfg2, blob, sz) == 0) {
        fprintf(stderr, "FAIL: PTCF corruption not detected\n");
        fails++;
    }

    /* 2. Raw IEEE 802.2 LLC2 frame TX & RX hook */
    net_init(&ns, my_mac, my_ip, capture_tx, NULL);
    ns.raw_l2_cb = on_raw_l2;
    {
        const uint8_t llc[4] = {0x04, 0x04, 0x7F, 0x00};
        net_tx_raw_l2(&ns, peer_mac, llc, 4u);
        if (last_tx_len != 18u || last_tx[12] != 0x00u || last_tx[13] != 0x04u) {
            fprintf(stderr, "FAIL: raw L2 TX framing\n");
            fails++;
        }
        net_rx_frame(&ns, last_tx, last_tx_len);
        if (raw_l2_len != 4u || raw_l2_got[0] != 0x04u || raw_l2_got[2] != 0x7Fu) {
            fprintf(stderr, "FAIL: raw L2 RX callback\n");
            fails++;
        }
    }

    /* 3. TCP connect + SYN-ACK + data + FIN */
    s = net_tcp_connect(&ns, peer_ip, peer_mac, 40000u, 23u);
    if (s < 0 || ns.sockets[s].state != TCP_SYN_SENT) {
        fprintf(stderr, "FAIL: TCP connect\n");
        fails++;
    }
    /* Synthesize SYN+ACK from peer */
    {
        uint8_t synack[54];
        memset(synack, 0, sizeof(synack));
        memcpy(synack, my_mac, 6);
        memcpy(synack + 6, peer_mac, 6);
        synack[12] = 0x08; synack[13] = 0x00;
        synack[14] = 0x45; synack[17] = 40; synack[23] = 6;
        memcpy(synack + 26, peer_ip, 4);
        memcpy(synack + 30, my_ip, 4);
        synack[34] = 0; synack[35] = 23;       /* sport = 23 */
        synack[36] = 0x9C; synack[37] = 0x40;  /* dport = 40000 */
        synack[46] = 0x50; synack[47] = 0x12;  /* SYN+ACK */
        net_rx_frame(&ns, synack, sizeof(synack));
        if (ns.sockets[s].state != TCP_ESTABLISHED) {
            fprintf(stderr, "FAIL: TCP established\n");
            fails++;
        }
        /* Inject 4 bytes of TCP payload */
        {
            uint8_t data_pkt[58];
            memcpy(data_pkt, synack, 54);
            data_pkt[17] = 44;
            data_pkt[47] = 0x18; /* PSH+ACK */
            data_pkt[41] = 1;    /* seq = 1 */
            memcpy(data_pkt + 54, "5250", 4);
            net_rx_frame(&ns, data_pkt, sizeof(data_pkt));
            {
                uint8_t rx[8];
                int n = net_tcp_recv(&ns, s, rx, 8);
                if (n != 4 || memcmp(rx, "5250", 4) != 0) {
                    fprintf(stderr, "FAIL: TCP recv data\n");
                    fails++;
                }
            }
        }
        net_tcp_close(&ns, s);
        if (ns.sockets[s].state != TCP_FIN_WAIT) {
            fprintf(stderr, "FAIL: TCP close\n");
            fails++;
        }
    }

    printf("Pano5250 M4 Net & PTCF test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
