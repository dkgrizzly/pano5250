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

static uint16_t verify_tcp_cksum(const uint8_t *frame, uint16_t tcp_len)
{
    uint32_t sum = 0u;
    uint16_t i;
    const uint8_t *ip = frame + 14;
    const uint8_t *seg = frame + 34;
    sum += ((uint32_t)ip[12] << 8) | ip[13];
    sum += ((uint32_t)ip[14] << 8) | ip[15];
    sum += ((uint32_t)ip[16] << 8) | ip[17];
    sum += ((uint32_t)ip[18] << 8) | ip[19];
    sum += 6u;
    sum += tcp_len;
    for (i = 0u; i + 1u < tcp_len; i = (uint16_t)(i + 2u)) {
        sum += ((uint32_t)seg[i] << 8) | seg[i + 1u];
    }
    if (tcp_len & 1u) sum += (uint32_t)seg[tcp_len - 1u] << 8;
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum);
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

    /* 2b. ARP request & reply learning */
    if (net_tx_arp_request(&ns, peer_ip) != 0 || last_tx_len != 42u ||
        last_tx[12] != 0x08u || last_tx[13] != 0x06u || last_tx[21] != 1u) {
        fprintf(stderr, "FAIL: ARP request framing\n");
        fails++;
    }
    {
        uint8_t arp_rep[42];
        memset(arp_rep, 0, sizeof(arp_rep));
        memcpy(arp_rep, my_mac, 6);
        memcpy(arp_rep + 6, peer_mac, 6);
        arp_rep[12] = 0x08u; arp_rep[13] = 0x06u;
        arp_rep[15] = 1u; arp_rep[16] = 0x08u;
        arp_rep[18] = 6u; arp_rep[19] = 4u;
        arp_rep[21] = 2u; /* reply */
        memcpy(arp_rep + 22, peer_mac, 6);
        memcpy(arp_rep + 28, peer_ip, 4);
        memcpy(arp_rep + 32, my_mac, 6);
        memcpy(arp_rep + 38, my_ip, 4);
        net_rx_frame(&ns, arp_rep, sizeof(arp_rep));
        if (!ns.peer_valid || memcmp(ns.peer_mac, peer_mac, 6) != 0 ||
            memcmp(ns.peer_ip, peer_ip, 4) != 0) {
            fprintf(stderr, "FAIL: ARP reply learning\n");
            fails++;
        }
    }

    /* 3. TCP connect + RFC 793 checksum + SYN-ACK + data + dup + FIN + RST */
    s = net_tcp_connect(&ns, peer_ip, peer_mac, 40000u, 23u);
    if (s < 0 || ns.sockets[s].state != TCP_SYN_SENT) {
        fprintf(stderr, "FAIL: TCP connect\n");
        fails++;
    }
    if (verify_tcp_cksum(last_tx, 20u) != 0u || (last_tx[50] == 0u && last_tx[51] == 0u)) {
        fprintf(stderr, "FAIL: TCP SYN checksum invalid\n");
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
            /* Re-inject duplicate segment (seq=1) - must be ignored */
            net_rx_frame(&ns, data_pkt, sizeof(data_pkt));
            {
                uint8_t rx[8];
                int n = net_tcp_recv(&ns, s, rx, 8);
                if (n != 4 || memcmp(rx, "5250", 4) != 0) {
                    fprintf(stderr, "FAIL: TCP recv data/dedup (n=%d)\n", n);
                    fails++;
                }
            }
            /* Check checksum on odd-length TCP send */
            if (net_tcp_send(&ns, s, (const uint8_t *)"ABC", 3u) != 3 ||
                verify_tcp_cksum(last_tx, 23u) != 0u) {
                fprintf(stderr, "FAIL: TCP odd-len send checksum\n");
                fails++;
            }
            /* Check 1-byte RFC 1122 TCP keepalive probe and rx_seq tracking */
            {
                uint32_t saved_nxt = ns.sockets[s].snd_nxt;
                uint32_t saved_rx  = ns.sockets[s].rx_seq;
                uint32_t sent_seq;
                uint8_t  ack_pkt[54];
                if (net_tcp_keepalive(&ns, s) != 0 || last_tx_len != 55u ||
                    last_tx[47] != 0x10u || verify_tcp_cksum(last_tx, 21u) != 0u ||
                    ns.sockets[s].snd_nxt != saved_nxt) {
                    fprintf(stderr, "FAIL: TCP keepalive probe framing\n");
                    fails++;
                }
                sent_seq = ((uint32_t)last_tx[38] << 24) | ((uint32_t)last_tx[39] << 16) |
                           ((uint32_t)last_tx[40] << 8)  | (uint32_t)last_tx[41];
                if (sent_seq != (saved_nxt - 1u)) {
                    fprintf(stderr, "FAIL: TCP keepalive seq (got 0x%x exp 0x%x)\n",
                            sent_seq, saved_nxt - 1u);
                    fails++;
                }
                memcpy(ack_pkt, synack, 54);
                ack_pkt[47] = 0x10u; /* 0-byte ACK */
                net_rx_frame(&ns, ack_pkt, sizeof(ack_pkt));
                if (ns.sockets[s].rx_seq != (saved_rx + 1u)) {
                    fprintf(stderr, "FAIL: TCP rx_seq did not advance on ACK\n");
                    fails++;
                }
            }
        }
        net_tcp_close(&ns, s);
        if (ns.sockets[s].state != TCP_FIN_WAIT) {
            fprintf(stderr, "FAIL: TCP close\n");
            fails++;
        }
        /* Check RST closes socket immediately */
        s = net_tcp_connect(&ns, peer_ip, peer_mac, 40001u, 23u);
        if (s >= 0) {
            uint8_t rst_pkt[54];
            memcpy(rst_pkt, synack, 54);
            rst_pkt[36] = 0x9C; rst_pkt[37] = 0x41; /* dport = 40001 */
            rst_pkt[47] = 0x04; /* RST */
            net_rx_frame(&ns, rst_pkt, sizeof(rst_pkt));
            if (ns.sockets[s].state != TCP_CLOSED) {
                fprintf(stderr, "FAIL: TCP RST did not close socket\n");
                fails++;
            }
        } else {
            fprintf(stderr, "FAIL: second TCP connect\n");
            fails++;
        }
    }

    /* Multi-host ARP cache lookup */
    {
        const uint8_t ip2[4]   = {10, 0, 0, 99};
        const uint8_t mac2[6]  = {0x02, 0x52, 0x50, 0x00, 0x00, 0x99};
        uint8_t got_mac[6];
        uint8_t arp_rep2[42];
        memset(arp_rep2, 0, sizeof(arp_rep2));
        memcpy(arp_rep2, my_mac, 6);
        memcpy(arp_rep2 + 6, mac2, 6);
        arp_rep2[12] = 0x08u; arp_rep2[13] = 0x06u;
        arp_rep2[15] = 1u; arp_rep2[16] = 0x08u;
        arp_rep2[18] = 6u; arp_rep2[19] = 4u;
        arp_rep2[21] = 2u;
        memcpy(arp_rep2 + 22, mac2, 6);
        memcpy(arp_rep2 + 28, ip2, 4);
        memcpy(arp_rep2 + 32, my_mac, 6);
        memcpy(arp_rep2 + 38, my_ip, 4);
        net_rx_frame(&ns, arp_rep2, sizeof(arp_rep2));
        if (net_arp_lookup(&ns, peer_ip, got_mac) != 0 || memcmp(got_mac, peer_mac, 6) != 0 ||
            net_arp_lookup(&ns, ip2, got_mac) != 0 || memcmp(got_mac, mac2, 6) != 0) {
            fprintf(stderr, "FAIL: ARP cache multi-host lookup\n");
            fails++;
        }
        /* TCP remote-IP demux: packet from ip2 must not hit peer_ip socket */
        s = net_tcp_connect(&ns, peer_ip, peer_mac, 40005u, 23u);
        if (s >= 0) {
            uint8_t fake[54];
            memset(fake, 0, sizeof(fake));
            fake[12] = 0x08u; fake[14] = 0x45u;
            fake[17] = 40u; fake[23] = 6u;
            memcpy(fake + 26, ip2, 4);
            memcpy(fake + 30, my_ip, 4);
            fake[34] = 0; fake[35] = 23u;
            fake[36] = 0x9C; fake[37] = 0x45; /* 40005 */
            fake[46] = 0x50u; fake[47] = 0x04u; /* RST */
            net_rx_frame(&ns, fake, sizeof(fake));
            if (ns.sockets[s].state != TCP_SYN_SENT) {
                fprintf(stderr, "FAIL: TCP demux matched wrong remote IP\n");
                fails++;
            }
            (void)net_tcp_close(&ns, s);
        }
    }

    printf("Pano5250 M4 Net & PTCF test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
