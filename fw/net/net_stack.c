/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room bare-metal L2/ARP/IPv4/ICMP/UDP/TCP stack */

#include "pano5250_mem.h"
#include "pano5250_net.h"

static uint16_t rd16be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t rd32be(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void wr16be(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void wr32be(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v & 0xFFu);
}

static uint16_t ip_checksum(const uint8_t *buf, uint16_t len)
{
    uint32_t sum = 0u;
    uint16_t i;
    for (i = 0; i + 1u < len; i = (uint16_t)(i + 2u)) {
        sum += rd16be(buf + i);
    }
    if (len & 1u) sum += (uint32_t)buf[len - 1u] << 8;
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum);
}

void net_init(net_stack_t *ns, const uint8_t mac[6], const uint8_t ip[4],
              net_tx_frame_fn tx_fn, void *tx_ctx)
{
    memset(ns, 0, sizeof(*ns));
    memcpy(ns->local_mac, mac, 6);
    memcpy(ns->local_ip, ip, 4);
    ns->tx_fn  = tx_fn;
    ns->tx_ctx = tx_ctx;
    ns->ip_id  = 1u;
}

int net_tx_raw_l2(net_stack_t *ns, const uint8_t dst_mac[6],
                  const uint8_t *payload, uint16_t pay_len)
{
    uint8_t *frame = ns->tx_frame;
    if (!ns->tx_fn || pay_len > 1500u) return -1;
    memcpy(frame, dst_mac, 6);
    memcpy(frame + 6, ns->local_mac, 6);
    wr16be(frame + 12, pay_len); /* IEEE 802.3 length field <= 1500 */
    memcpy(frame + 14, payload, pay_len);
    return ns->tx_fn(ns->tx_ctx, frame, (uint16_t)(14u + pay_len));
}

static int tx_ipv4_hdr(net_stack_t *ns, uint8_t frame[1514], const uint8_t dst_ip[4],
                       const uint8_t dst_mac[6], uint8_t proto, uint16_t pay_len)
{
    uint16_t tot_len = (uint16_t)(20u + pay_len);
    if (!ns->tx_fn || (uint32_t)14u + tot_len > 1514u) return -1;
    memcpy(frame, dst_mac, 6);
    memcpy(frame + 6, ns->local_mac, 6);
    wr16be(frame + 12, 0x0800u);
    frame[14] = 0x45u;
    frame[15] = 0x00u;
    wr16be(frame + 16, tot_len);
    wr16be(frame + 18, ns->ip_id++);
    wr16be(frame + 20, 0x0000u);
    frame[22] = 64u;
    frame[23] = proto;
    wr16be(frame + 24, 0u);
    memcpy(frame + 26, ns->local_ip, 4);
    memcpy(frame + 30, dst_ip, 4);
    wr16be(frame + 24, ip_checksum(frame + 14, 20u));
    return ns->tx_fn(ns->tx_ctx, frame, (uint16_t)(14u + tot_len));
}

static int tx_ipv4(net_stack_t *ns, const uint8_t dst_ip[4], const uint8_t dst_mac[6],
                   uint8_t proto, const uint8_t *pay, uint16_t pay_len)
{
    uint8_t *frame = ns->tx_frame;
    if ((uint32_t)34u + pay_len > sizeof(ns->tx_frame)) return -1;
    memcpy(frame + 34, pay, pay_len);
    return tx_ipv4_hdr(ns, frame, dst_ip, dst_mac, proto, pay_len);
}

int net_tx_udp(net_stack_t *ns, const uint8_t dst_ip[4], const uint8_t dst_mac[6],
               uint16_t src_port, uint16_t dst_port,
               const uint8_t *data, uint16_t len)
{
    uint8_t *frame = ns->tx_frame;
    uint8_t *udp = frame + 34;
    uint16_t ulen = (uint16_t)(8u + len);
    if ((uint32_t)34u + ulen > sizeof(ns->tx_frame)) return -1;
    wr16be(udp, src_port);
    wr16be(udp + 2, dst_port);
    wr16be(udp + 4, ulen);
    wr16be(udp + 6, 0u);
    if (len > 0u) memcpy(udp + 8, data, len);
    return tx_ipv4_hdr(ns, frame, dst_ip, dst_mac, 17u, ulen);
}

static uint16_t tcp_checksum(const uint8_t src_ip[4], const uint8_t dst_ip[4],
                             const uint8_t *seg, uint16_t seg_len)
{
    uint32_t sum = 0u;
    uint16_t i;
    sum += rd16be(src_ip);
    sum += rd16be(src_ip + 2);
    sum += rd16be(dst_ip);
    sum += rd16be(dst_ip + 2);
    sum += 6u;       /* IPPROTO_TCP */
    sum += seg_len;
    for (i = 0u; i + 1u < seg_len; i = (uint16_t)(i + 2u)) {
        sum += rd16be(seg + i);
    }
    if (seg_len & 1u) {
        sum += (uint32_t)seg[seg_len - 1u] << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return (uint16_t)(~sum);
}

int net_tx_arp_request(net_stack_t *ns, const uint8_t target_ip[4])
{
    uint8_t req[42];
    if (!ns->tx_fn) return -1;
    memset(req, 0xFF, 6);
    memcpy(req + 6, ns->local_mac, 6);
    wr16be(req + 12, 0x0806u);
    wr16be(req + 14, 1u);      /* Ethernet */
    wr16be(req + 16, 0x0800u); /* IPv4 */
    req[18] = 6u;
    req[19] = 4u;
    wr16be(req + 20, 1u);      /* ARP request */
    memcpy(req + 22, ns->local_mac, 6);
    memcpy(req + 28, ns->local_ip, 4);
    memset(req + 32, 0x00, 6);
    memcpy(req + 38, target_ip, 4);
    return ns->tx_fn(ns->tx_ctx, req, 42u);
}

void net_next_hop(const net_stack_t *ns, const uint8_t dst_ip[4], uint8_t hop_out[4])
{
    uint8_t has_mask = (uint8_t)(ns->netmask[0] | ns->netmask[1] | ns->netmask[2] | ns->netmask[3]);
    uint8_t has_gw   = (uint8_t)(ns->gateway[0] | ns->gateway[1] | ns->gateway[2] | ns->gateway[3]);
    if (has_mask && has_gw) {
        int i;
        for (i = 0; i < 4; i++) {
            if ((ns->local_ip[i] & ns->netmask[i]) != (dst_ip[i] & ns->netmask[i])) {
                memcpy(hop_out, ns->gateway, 4);
                return;
            }
        }
    }
    memcpy(hop_out, dst_ip, 4);
}

static int tx_tcp_seg(net_stack_t *ns, net_tcp_sock_t *s, uint8_t flags,
                      const uint8_t *data, uint16_t len)
{
    uint8_t *frame = ns->tx_frame;
    uint8_t *seg = frame + 34;
    uint16_t seg_len = (uint16_t)(20u + len);
    if ((uint32_t)34u + seg_len > sizeof(ns->tx_frame)) return -1;
    wr16be(seg, s->local_port);
    wr16be(seg + 2, s->remote_port);
    wr32be(seg + 4, s->snd_nxt);
    wr32be(seg + 8, s->rcv_nxt);
    seg[12] = 0x50u;
    seg[13] = flags;
    {
        uint16_t win = (uint16_t)((sizeof(s->rx_buf) > s->rx_len)
                                  ? (sizeof(s->rx_buf) - s->rx_len) : 0u);
        wr16be(seg + 14, win);
    }
    wr16be(seg + 16, 0u);
    wr16be(seg + 18, 0u);
    if (len > 0u) memcpy(seg + 20, data, len);
    wr16be(seg + 16, tcp_checksum(ns->local_ip, s->remote_ip, seg, seg_len));
    return tx_ipv4_hdr(ns, frame, s->remote_ip, s->remote_mac, 6u, seg_len);
}

int net_tcp_connect(net_stack_t *ns, const uint8_t dst_ip[4], const uint8_t dst_mac[6],
                    uint16_t local_port, uint16_t remote_port)
{
    int i;
    for (i = 0; i < NET_MAX_SOCKETS; i++) {
        if (ns->sockets[i].state == TCP_CLOSED) {
            net_tcp_sock_t *s = &ns->sockets[i];
            memset(s, 0, sizeof(*s));
            s->local_port  = local_port;
            s->remote_port = remote_port;
            memcpy(s->remote_ip, dst_ip, 4);
            memcpy(s->remote_mac, dst_mac, 6);
            s->snd_nxt = 0x1000u + (uint32_t)i * 0x100u;
            s->state   = TCP_SYN_SENT;
            tx_tcp_seg(ns, s, 0x02u, NULL, 0u); /* SYN */
            s->snd_nxt += 1u;
            return i;
        }
    }
    return -1;
}

int net_tcp_send(net_stack_t *ns, int sock_id, const uint8_t *data, uint16_t len)
{
    net_tcp_sock_t *s;
    if (sock_id < 0 || sock_id >= NET_MAX_SOCKETS) return -1;
    s = &ns->sockets[sock_id];
    if (s->state != TCP_ESTABLISHED) return -1;
    if (tx_tcp_seg(ns, s, 0x18u, data, len) != 0) return -1; /* PSH+ACK */
    s->snd_nxt += len;
    return (int)len;
}

int net_tcp_keepalive(net_stack_t *ns, int sock_id)
{
    net_tcp_sock_t *s;
    uint32_t saved_nxt;
    uint8_t z = 0u;
    int rc;
    if (sock_id < 0 || sock_id >= NET_MAX_SOCKETS) return -1;
    s = &ns->sockets[sock_id];
    if (s->state != TCP_ESTABLISHED) return -1;
    saved_nxt = s->snd_nxt;
    s->snd_nxt = saved_nxt - 1u;
    rc = tx_tcp_seg(ns, s, 0x10u, &z, 1u); /* RFC 1122 1-byte ACK probe */
    s->snd_nxt = saved_nxt;
    return rc;
}

int net_tcp_recv(net_stack_t *ns, int sock_id, uint8_t *out, uint16_t max_len)
{
    net_tcp_sock_t *s;
    uint16_t n;
    if (sock_id < 0 || sock_id >= NET_MAX_SOCKETS) return -1;
    s = &ns->sockets[sock_id];
    n = (s->rx_len < max_len) ? s->rx_len : max_len;
    if (n > 0u) {
        memcpy(out, s->rx_buf, n);
        if (n < s->rx_len) {
            memmove(s->rx_buf, s->rx_buf + n, (size_t)(s->rx_len - n));
        }
        s->rx_len = (uint16_t)(s->rx_len - n);
    }
    return (int)n;
}

int net_tcp_close(net_stack_t *ns, int sock_id)
{
    net_tcp_sock_t *s;
    if (sock_id < 0 || sock_id >= NET_MAX_SOCKETS) return -1;
    s = &ns->sockets[sock_id];
    if (s->state == TCP_ESTABLISHED) {
        tx_tcp_seg(ns, s, 0x11u, NULL, 0u); /* FIN+ACK */
        s->snd_nxt += 1u;
        s->state = TCP_FIN_WAIT;
    } else {
        s->state = TCP_CLOSED;
    }
    return 0;
}

static void arp_cache_put(net_stack_t *ns, const uint8_t ip[4], const uint8_t mac[6])
{
    int i;
    for (i = 0; i < NET_ARP_CACHE_SIZE; i++) {
        if (ns->arp_cache[i].valid && memcmp(ns->arp_cache[i].ip, ip, 4) == 0) {
            memcpy(ns->arp_cache[i].mac, mac, 6);
            return;
        }
    }
    i = (int)(ns->arp_next % NET_ARP_CACHE_SIZE);
    memcpy(ns->arp_cache[i].ip, ip, 4);
    memcpy(ns->arp_cache[i].mac, mac, 6);
    ns->arp_cache[i].valid = 1u;
    ns->arp_next = (uint8_t)((ns->arp_next + 1u) % NET_ARP_CACHE_SIZE);
}

int net_arp_lookup(const net_stack_t *ns, const uint8_t ip[4], uint8_t mac_out[6])
{
    int i;
    for (i = 0; i < NET_ARP_CACHE_SIZE; i++) {
        if (ns->arp_cache[i].valid && memcmp(ns->arp_cache[i].ip, ip, 4) == 0) {
            if (mac_out) memcpy(mac_out, ns->arp_cache[i].mac, 6);
            return 0;
        }
    }
    return -1;
}

static void handle_arp(net_stack_t *ns, const uint8_t *frame, uint16_t len)
{
    uint16_t oper;
    if (len < 42u) return;
    oper = rd16be(frame + 20);
    ns->rx_arp_count++;
    if (oper == 1u && memcmp(frame + 38, ns->local_ip, 4) == 0 && ns->tx_fn) {
        uint8_t rep[42];
        arp_cache_put(ns, frame + 28, frame + 22);
        memcpy(rep, frame + 6, 6);
        memcpy(rep + 6, ns->local_mac, 6);
        wr16be(rep + 12, 0x0806u);
        wr16be(rep + 14, 1u);
        wr16be(rep + 16, 0x0800u);
        rep[18] = 6u;
        rep[19] = 4u;
        wr16be(rep + 20, 2u); /* reply */
        memcpy(rep + 22, ns->local_mac, 6);
        memcpy(rep + 28, ns->local_ip, 4);
        memcpy(rep + 32, frame + 22, 6);
        memcpy(rep + 38, frame + 28, 4);
        (void)ns->tx_fn(ns->tx_ctx, rep, 42u);
    } else if (oper == 2u && memcmp(frame + 38, ns->local_ip, 4) == 0) {
        memcpy(ns->peer_mac, frame + 22, 6);
        memcpy(ns->peer_ip, frame + 28, 4);
        ns->peer_valid = 1u;
        arp_cache_put(ns, frame + 28, frame + 22);
    }
}

void net_rx_frame(net_stack_t *ns, const uint8_t *frame, uint16_t len)
{
    uint16_t eth_type;
    if (len < 14u) return;
    eth_type = rd16be(frame + 12);

#ifndef NET_NO_RAW_L2
    /* IEEE 802.3 length <= 1500 -> Raw IEEE 802.2 LLC2 frame */
    if (eth_type <= 1500u) {
        uint16_t pay_len = (uint16_t)(len - 14u);
        if (eth_type < pay_len) pay_len = eth_type;
        ns->rx_raw_l2_count++;
        if (ns->raw_l2_cb) {
            ns->raw_l2_cb(ns->raw_l2_ctx, frame + 6, frame, eth_type, frame + 14, pay_len);
        }
        return;
    }
#endif

    if (eth_type == 0x0806u) {
        handle_arp(ns, frame, len);
        return;
    }

    if (eth_type == 0x0800u && len >= 34u) {
        const uint8_t *ip = frame + 14;
        uint8_t ihl = (uint8_t)((ip[0] & 0x0Fu) * 4u);
        uint16_t ip_tot = rd16be(ip + 2);
        uint8_t proto = ip[9];
        const uint8_t *pay = ip + ihl;
        uint16_t pay_len;

        if (ihl < 20u || ip_tot < ihl || (uint16_t)(14u + ip_tot) > len) return;
        pay_len = (uint16_t)(ip_tot - ihl);

        if (proto == 1u && pay_len >= 8u && pay[0] == 8u) {
            /* ICMP echo request -> echo reply (in-place in ns->tx_frame) */
            ns->rx_icmp_echo++;
            if (pay_len <= 1480u) {
                uint8_t src_ip[4];
                uint8_t src_mac[6];
                uint8_t *icmp = ns->tx_frame + 34;
                memcpy(src_ip, ip + 12, 4);
                memcpy(src_mac, frame + 6, 6);
                memmove(icmp, pay, pay_len);
                icmp[0] = 0u;
                wr16be(icmp + 2, 0u);
                wr16be(icmp + 2, ip_checksum(icmp, pay_len));
                (void)tx_ipv4_hdr(ns, ns->tx_frame, src_ip, src_mac, 1u, pay_len);
            }
        } else if (proto == 17u && pay_len >= 8u && ns->udp_cb) {
            uint16_t sport = rd16be(pay);
            uint16_t dport = rd16be(pay + 2);
            uint16_t ulen  = rd16be(pay + 4);
            if (ulen >= 8u && ulen <= pay_len) {
                ns->udp_cb(ns->udp_ctx, ip + 12, sport, dport, pay + 8, (uint16_t)(ulen - 8u));
            }
        } else if (proto == 6u && pay_len >= 20u) {
            uint16_t sport = rd16be(pay);
            uint16_t dport = rd16be(pay + 2);
            uint32_t seq   = rd32be(pay + 4);
            uint32_t ack   = rd32be(pay + 8);
            uint8_t  doff  = (uint8_t)((pay[12] >> 4) * 4u);
            uint8_t  flags = pay[13];
            int i, matched = 0;
            if (doff < 20u || doff > pay_len) return;
            for (i = 0; i < NET_MAX_SOCKETS; i++) {
                net_tcp_sock_t *s = &ns->sockets[i];
                if (s->state != TCP_CLOSED && s->local_port == dport && s->remote_port == sport &&
                    memcmp(s->remote_ip, ip + 12, 4) == 0) {
                    uint16_t dlen = (uint16_t)(pay_len - doff);
                    matched = 1;
                    if (flags & 0x04u) {
                        s->state = TCP_CLOSED;
                    } else if (s->state == TCP_SYN_SENT && (flags & 0x12u) == 0x12u) {
                        s->rcv_nxt = seq + 1u;
                        s->rx_seq++;
                        s->state   = TCP_ESTABLISHED;
                        (void)tx_tcp_seg(ns, s, 0x10u, NULL, 0u);
                    } else if (s->state == TCP_ESTABLISHED) {
                        s->rx_seq++;
                        if (dlen > 0u) {
                            if (seq == s->rcv_nxt && (uint32_t)s->rx_len + dlen <= sizeof(s->rx_buf)) {
                                memcpy(s->rx_buf + s->rx_len, pay + doff, dlen);
                                s->rx_len = (uint16_t)(s->rx_len + dlen);
                                s->rcv_nxt = seq + dlen;
                            }
                            /* ACK current rcv_nxt (also handles duplicate/out-of-order segments) */
                            (void)tx_tcp_seg(ns, s, 0x10u, NULL, 0u);
                        }
                        if ((flags & 0x01u) && (seq + dlen == s->rcv_nxt)) {
                            s->rcv_nxt += 1u;
                            s->state = TCP_CLOSED;
                            (void)tx_tcp_seg(ns, s, 0x10u, NULL, 0u);
                        }
                    } else if (s->state == TCP_FIN_WAIT && (flags & 0x10u)) {
                        s->state = TCP_CLOSED;
                    }
                    break;
                }
            }
            /* Reply with RFC 793 RST to close stale host sockets after reflashes */
            if (!matched && !(flags & 0x04u) && memcmp(ip + 16, ns->local_ip, 4) == 0) {
                uint8_t rst[20];
                wr16be(rst, dport);
                wr16be(rst + 2, sport);
                wr32be(rst + 4, ack);
                wr32be(rst + 8, 0u);
                rst[12] = 0x50u;
                rst[13] = 0x04u; /* RST */
                wr16be(rst + 14, 0u);
                wr16be(rst + 16, 0u);
                wr16be(rst + 18, 0u);
                wr16be(rst + 16, tcp_checksum(ns->local_ip, ip + 12, rst, 20u));
                (void)tx_ipv4(ns, ip + 12, frame + 6, 6u, rst, 20u);
            }
        }
    }
}
