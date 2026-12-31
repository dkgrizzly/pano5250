/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room RFC 2131 DHCP client (Option 224) & UDP 5250 broker */

#include "pano5250_mem.h"
#include "pano5250_dhcp.h"

#define DHCP_MAGIC 0x63825363u

static uint32_t rd32be(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void wr32be(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static int parse_ipv4_slice(const char *s, uint16_t len, uint8_t out[4], uint16_t *consumed)
{
    uint16_t i = 0u;
    int oct = 0;
    for (oct = 0; oct < 4; oct++) {
        uint32_t val = 0u;
        int digits = 0;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            val = val * 10u + (uint32_t)(s[i] - '0');
            if (val > 255u) return -1;
            digits++;
            i++;
        }
        if (digits == 0) return -1;
        out[oct] = (uint8_t)val;
        if (oct < 3) {
            if (i >= len || s[i] != '.') return -1;
            i++;
        }
    }
    if (consumed) *consumed = i;
    return 0;
}

int dhcp_parse_opt224(const uint8_t *val, uint8_t len, uint8_t ip_out[4], uint16_t *port_out)
{
    static const char pfx[] = "panos38=";
    uint16_t i = 0u;
    uint16_t used = 0u;
    uint8_t ip[4];
    uint32_t port = BROKER_DEFAULT_PORT;

    if (len <= 8u) return -1;
    for (i = 0u; i < 8u; i++) {
        if ((char)val[i] != pfx[i]) return -1;
    }
    if (parse_ipv4_slice((const char *)(val + 8u), (uint16_t)(len - 8u), ip, &used) != 0) {
        return -1;
    }
    i = (uint16_t)(8u + used);
    if (i < len) {
        int digits = 0;
        if (val[i] != ':') return -1;
        i++;
        port = 0u;
        while (i < len && val[i] >= '0' && val[i] <= '9') {
            port = port * 10u + (uint32_t)(val[i] - '0');
            if (port > 65535u) return -1;
            digits++;
            i++;
        }
        if (digits == 0 || port == 0u) return -1;
    }
    if (i != len) return -1;

    memcpy(ip_out, ip, 4);
    *port_out = (uint16_t)port;
    return 0;
}

void dhcp_broker_init(dhcp_broker_t *db, uint32_t xid)
{
    memset(db, 0, sizeof(*db));
    db->xid   = xid;
    db->state = DHCP_ST_DISCOVER;
}

static uint16_t build_dhcp_base(const dhcp_broker_t *db, const net_stack_t *ns,
                                uint8_t msg_type, uint8_t pkt[300])
{
    uint16_t o = 240u;
    memset(pkt, 0, 300u);
    pkt[0] = 1u; /* BOOTREQUEST */
    pkt[1] = 1u; /* Ethernet */
    pkt[2] = 6u;
    wr32be(pkt + 4, db->xid);
    pkt[10] = 0x80u; /* Broadcast flag */
    memcpy(pkt + 28, ns->local_mac, 6);
    wr32be(pkt + 236, DHCP_MAGIC);

    pkt[o++] = 53u; pkt[o++] = 1u; pkt[o++] = msg_type;
    pkt[o++] = 12u; pkt[o++] = 8u;
    memcpy(pkt + o, "pano5250", 8); o = (uint16_t)(o + 8u);
    /* Parameter Request List: mask(1), router(3), DNS(6), lease(51), panos38(224) */
    pkt[o++] = 55u; pkt[o++] = 5u;
    pkt[o++] = 1u;  pkt[o++] = 3u; pkt[o++] = 6u; pkt[o++] = 51u; pkt[o++] = DHCP_OPT_PANOS38;
    return o;
}

int dhcp_tx_discover(dhcp_broker_t *db, net_stack_t *ns)
{
    static const uint8_t bcast_mac[6] = {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};
    static const uint8_t bcast_ip[4]  = {255u, 255u, 255u, 255u};
    uint8_t pkt[300];
    uint16_t o;
    memset(ns->local_ip, 0, 4);
    o = build_dhcp_base(db, ns, 1u, pkt);
    pkt[o++] = 255u;
    db->state = DHCP_ST_DISCOVER;
    db->retries++;
    return net_tx_udp(ns, bcast_ip, bcast_mac, DHCP_CLIENT_PORT, DHCP_SERVER_PORT, pkt, 300u);
}

int dhcp_tx_request(dhcp_broker_t *db, net_stack_t *ns)
{
    static const uint8_t bcast_mac[6] = {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};
    static const uint8_t bcast_ip[4]  = {255u, 255u, 255u, 255u};
    uint8_t pkt[300];
    uint16_t o;
    o = build_dhcp_base(db, ns, 3u, pkt);
    pkt[o++] = 50u; pkt[o++] = 4u;
    memcpy(pkt + o, db->offer_ip, 4); o = (uint16_t)(o + 4u);
    pkt[o++] = 54u; pkt[o++] = 4u;
    memcpy(pkt + o, db->server_ip, 4); o = (uint16_t)(o + 4u);
    pkt[o++] = 255u;
    db->state = DHCP_ST_REQUEST;
    db->retries++;
    return net_tx_udp(ns, bcast_ip, bcast_mac, DHCP_CLIENT_PORT, DHCP_SERVER_PORT, pkt, 300u);
}

int broker_tx_alloc(dhcp_broker_t *db, net_stack_t *ns, const uint8_t dst_mac[6], uint8_t slot)
{
    char cmd[16];
    uint16_t n = 0u;
    memcpy(cmd, "ALLOC ", 6); n = 6u;
    if (slot >= 10u) {
        cmd[n++] = (char)('0' + (slot / 10u));
    }
    cmd[n++] = (char)('0' + (slot % 10u));
    cmd[n++] = '\n';
    db->broker_state = BROKER_ST_WAITING;
    db->broker_retries++;
    return net_tx_udp(ns, db->broker_ip, dst_mac,
                      BROKER_LOCAL_PORT, db->broker_port,
                      (const uint8_t *)cmd, n);
}

static void handle_broker_reply(dhcp_broker_t *db, const uint8_t *data, uint16_t len)
{
    uint16_t i = 0u;
    uint32_t port = 0u;
    int got_port = 0;

    if (len < 8u || memcmp(data, "OK ", 3) != 0) {
        if (len >= 3u && memcmp(data, "ERR", 3) == 0) {
            db->broker_state = BROKER_ST_FAIL;
        }
        return;
    }

    for (i = 3u; i + 5u <= len; i++) {
        if (memcmp(data + i, "PORT=", 5) == 0) {
            uint16_t j = (uint16_t)(i + 5u);
            port = 0u;
            while (j < len && data[j] >= '0' && data[j] <= '9') {
                port = port * 10u + (uint32_t)(data[j] - '0');
                j++;
            }
            if (port > 0u && port <= 65535u) got_port = 1;
        } else if (memcmp(data + i, "LU=", 3) == 0) {
            uint16_t j = (uint16_t)(i + 3u);
            uint16_t k = 0u;
            while (j < len && data[j] > ' ' && k < (uint16_t)(sizeof(db->alloc_lu) - 1u)) {
                db->alloc_lu[k++] = (char)data[j++];
            }
            db->alloc_lu[k] = '\0';
        }
    }

    if (got_port) {
        db->alloc_port   = (uint16_t)port;
        db->broker_state = BROKER_ST_OK;
    }
}

void dhcp_broker_udp_rx(dhcp_broker_t *db, net_stack_t *ns,
                        const uint8_t src_ip[4], uint16_t src_port, uint16_t dst_port,
                        const uint8_t *data, uint16_t len)
{
    (void)src_ip;
    if (dst_port == BROKER_LOCAL_PORT && src_port == db->broker_port &&
        db->broker_state == BROKER_ST_WAITING) {
        handle_broker_reply(db, data, len);
        return;
    }

    if (dst_port != DHCP_CLIENT_PORT || len < 244u) return;
    if (data[0] != 2u || data[1] != 1u || data[2] != 6u) return;
    if (rd32be(data + 4) != db->xid) return;
    if (memcmp(data + 28, ns->local_mac, 6) != 0) return;
    if (rd32be(data + 236) != DHCP_MAGIC) return;

    {
        uint8_t msg_type = 0u;
        uint8_t srv_id[4] = {0, 0, 0, 0};
        uint8_t mask[4]   = {0, 0, 0, 0};
        uint8_t gw[4]     = {0, 0, 0, 0};
        uint8_t dns[4]    = {0, 0, 0, 0};
        uint8_t opt_ip[4] = {0, 0, 0, 0};
        uint16_t opt_port = 0u;
        uint8_t opt_ok    = 0u;
        uint32_t lease    = 0u;
        uint16_t o = 240u;

        while (o < len) {
            uint8_t opt = data[o++];
            uint8_t olen;
            if (opt == 255u) break;
            if (opt == 0u) continue;
            if (o >= len) break;
            olen = data[o++];
            if ((uint32_t)o + olen > len) break;
            if (opt == 53u && olen >= 1u) {
                msg_type = data[o];
            } else if (opt == 54u && olen >= 4u) {
                memcpy(srv_id, data + o, 4);
            } else if (opt == 1u && olen >= 4u) {
                memcpy(mask, data + o, 4);
            } else if (opt == 3u && olen >= 4u) {
                memcpy(gw, data + o, 4);
            } else if (opt == 6u && olen >= 4u) {
                memcpy(dns, data + o, 4);
            } else if (opt == 51u && olen >= 4u) {
                lease = rd32be(data + o);
            } else if (opt == DHCP_OPT_PANOS38) {
                if (dhcp_parse_opt224(data + o, olen, opt_ip, &opt_port) == 0) {
                    opt_ok = 1u;
                }
            }
            o = (uint16_t)(o + olen);
        }

        if (msg_type == 2u && db->state == DHCP_ST_DISCOVER) { /* OFFER */
            memcpy(db->offer_ip, data + 16, 4);
            memcpy(db->server_ip, srv_id, 4);
            (void)dhcp_tx_request(db, ns);
        } else if (msg_type == 5u && db->state == DHCP_ST_REQUEST) { /* ACK */
            memcpy(db->assigned_ip, data + 16, 4);
            memcpy(db->netmask, mask, 4);
            memcpy(db->gateway, gw, 4);
            memcpy(db->dns_ip, dns, 4);
            db->lease_sec    = lease;
            db->opt224_valid = opt_ok;
            if (opt_ok) {
                memcpy(db->broker_ip, opt_ip, 4);
                db->broker_port = opt_port;
            }
            memcpy(ns->local_ip, db->assigned_ip, 4);
            memcpy(ns->netmask, db->netmask, 4);
            memcpy(ns->gateway, db->gateway, 4);
            memcpy(ns->dns_ip, db->dns_ip, 4);
            db->state = DHCP_ST_BOUND;
        } else if (msg_type == 6u) { /* NAK */
            db->state = DHCP_ST_DISCOVER;
        }
    }
}
