/* SPDX-License-Identifier: MIT */
/* Pano5250 — Bare-metal L2/IPv4/UDP/TCP network stack with raw IEEE 802.2 hook */

#ifndef PANO5250_NET_H
#define PANO5250_NET_H

#include <stdint.h>

#ifndef NET_MAX_SOCKETS
#define NET_MAX_SOCKETS 8
#endif

#ifndef NET_TCP_RX_BUF
#define NET_TCP_RX_BUF 2048
#endif

#ifndef NET_ARP_CACHE_SIZE
#define NET_ARP_CACHE_SIZE 8
#endif

typedef struct {
    uint8_t ip[4];
    uint8_t mac[6];
    uint8_t valid;
} net_arp_entry_t;

typedef int (*net_tx_frame_fn)(void *ctx, const uint8_t *frame, uint16_t len);
typedef void (*net_raw_l2_rx_fn)(void *ctx, const uint8_t src_mac[6],
                                 const uint8_t dst_mac[6], uint16_t len_field,
                                 const uint8_t *payload, uint16_t pay_len);
typedef void (*net_udp_rx_fn)(void *ctx, const uint8_t src_ip[4],
                              uint16_t src_port, uint16_t dst_port,
                              const uint8_t *data, uint16_t len);

typedef enum {
    TCP_CLOSED = 0,
    TCP_SYN_SENT,
    TCP_ESTABLISHED,
    TCP_FIN_WAIT,
    TCP_CLOSE_WAIT
} net_tcp_state_t;

typedef struct {
    net_tcp_state_t state;
    uint16_t        local_port;
    uint16_t        remote_port;
    uint8_t         remote_ip[4];
    uint8_t         remote_mac[6];
    uint32_t        snd_nxt;
    uint32_t        rcv_nxt;
    uint32_t        rx_seq;
    uint8_t         rx_buf[NET_TCP_RX_BUF];
    uint16_t        rx_len;
} net_tcp_sock_t;

typedef struct {
    uint8_t          local_mac[6];
    uint8_t          local_ip[4];
    uint8_t          netmask[4];
    uint8_t          gateway[4];
    uint8_t          dns_ip[4];
    uint8_t          peer_mac[6];
    uint8_t          peer_ip[4];
    uint8_t          peer_valid;
    uint16_t         ip_id;
    net_tx_frame_fn  tx_fn;
    void            *tx_ctx;
    net_raw_l2_rx_fn raw_l2_cb;
    void            *raw_l2_ctx;
    net_udp_rx_fn    udp_cb;
    void            *udp_ctx;
    net_arp_entry_t  arp_cache[NET_ARP_CACHE_SIZE];
    uint8_t          arp_next;
    net_tcp_sock_t   sockets[NET_MAX_SOCKETS];
    uint8_t          tx_frame[1514];
    uint32_t         rx_arp_count;
    uint32_t         rx_icmp_echo;
    uint32_t         rx_raw_l2_count;
} net_stack_t;

void net_init(net_stack_t *ns, const uint8_t mac[6], const uint8_t ip[4],
              net_tx_frame_fn tx_fn, void *tx_ctx);
void net_rx_frame(net_stack_t *ns, const uint8_t *frame, uint16_t len);
int net_tx_arp_request(net_stack_t *ns, const uint8_t target_ip[4]);
int net_arp_lookup(const net_stack_t *ns, const uint8_t ip[4], uint8_t mac_out[6]);
void net_next_hop(const net_stack_t *ns, const uint8_t dst_ip[4], uint8_t hop_out[4]);
int net_tx_raw_l2(net_stack_t *ns, const uint8_t dst_mac[6],
                  const uint8_t *payload, uint16_t pay_len);
int net_tx_udp(net_stack_t *ns, const uint8_t dst_ip[4], const uint8_t dst_mac[6],
               uint16_t src_port, uint16_t dst_port,
               const uint8_t *data, uint16_t len);
int net_tcp_connect(net_stack_t *ns, const uint8_t dst_ip[4], const uint8_t dst_mac[6],
                    uint16_t local_port, uint16_t remote_port);
int net_tcp_send(net_stack_t *ns, int sock_id, const uint8_t *data, uint16_t len);
int net_tcp_keepalive(net_stack_t *ns, int sock_id);
int net_tcp_recv(net_stack_t *ns, int sock_id, uint8_t *out, uint16_t max_len);
int net_tcp_close(net_stack_t *ns, int sock_id);

#endif /* PANO5250_NET_H */
