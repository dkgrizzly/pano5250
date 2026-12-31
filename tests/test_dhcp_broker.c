/* SPDX-License-Identifier: MIT */
/* Pano5250 — Host unit test for DHCP client Option 224 & UDP 5250 session broker */

#include <stdio.h>
#include <string.h>
#include "pano5250_net.h"
#include "pano5250_dhcp.h"

static int fails = 0;
static uint8_t last_tx[1514];
static uint16_t last_tx_len = 0;

static void check(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        fails++;
    }
}

static int cap_tx(void *ctx, const uint8_t *frame, uint16_t len)
{
    (void)ctx;
    memcpy(last_tx, frame, len);
    last_tx_len = len;
    return 0;
}

static void wr32be(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static uint16_t build_dhcp_reply(uint8_t out[320], uint32_t xid, const uint8_t mac[6],
                                 uint8_t msg_type, const uint8_t yiaddr[4],
                                 const char *opt224)
{
    uint16_t o = 240u;
    memset(out, 0, 320u);
    out[0] = 2u; out[1] = 1u; out[2] = 6u;
    wr32be(out + 4, xid);
    memcpy(out + 16, yiaddr, 4);
    memcpy(out + 28, mac, 6);
    wr32be(out + 236, 0x63825363u);

    out[o++] = 53u; out[o++] = 1u; out[o++] = msg_type;
    out[o++] = 54u; out[o++] = 4u; out[o++] = 10; out[o++] = 25; out[o++] = 48; out[o++] = 1;
    out[o++] = 1u;  out[o++] = 4u; out[o++] = 255; out[o++] = 255; out[o++] = 252; out[o++] = 0;
    out[o++] = 3u;  out[o++] = 4u; out[o++] = 10; out[o++] = 25; out[o++] = 48; out[o++] = 1;
    out[o++] = 6u;  out[o++] = 4u; out[o++] = 10; out[o++] = 25; out[o++] = 48; out[o++] = 2;
    if (opt224) {
        uint8_t n = (uint8_t)strlen(opt224);
        out[o++] = 224u;
        out[o++] = n;
        memcpy(out + o, opt224, n);
        o = (uint16_t)(o + n);
    }
    out[o++] = 255u;
    return (o < 300u) ? 300u : o;
}

int main(void)
{
    uint8_t mac[6] = {0x02, 0x52, 0x50, 0x00, 0x50, 0xF6};
    uint8_t zero[4] = {0, 0, 0, 0};
    uint8_t offer_ip[4] = {10, 25, 50, 200};
    uint8_t srv_ip[4] = {10, 25, 48, 1};
    uint8_t ip[4];
    uint16_t port = 0u;
    net_stack_t ns;
    dhcp_broker_t db;
    uint8_t pkt[320];
    uint16_t plen;

    /* 1. Option 224 parser checks */
    check("opt224 valid host:port",
          dhcp_parse_opt224((const uint8_t *)"panos38=10.25.48.233:5250", 25u, ip, &port) == 0 &&
          ip[0] == 10 && ip[3] == 233 && port == 5250u);
    check("opt224 default port",
          dhcp_parse_opt224((const uint8_t *)"panos38=192.168.1.5", 19u, ip, &port) == 0 &&
          ip[0] == 192 && ip[3] == 5 && port == 5250u);
    check("opt224 rejects bad prefix",
          dhcp_parse_opt224((const uint8_t *)"other=10.0.0.1:5250", 19u, ip, &port) != 0);
    check("opt224 rejects bad port",
          dhcp_parse_opt224((const uint8_t *)"panos38=10.0.0.1:99999", 22u, ip, &port) != 0);

    /* 2. Full DISCOVER -> OFFER -> REQUEST -> ACK with Option 224 */
    net_init(&ns, mac, zero, cap_tx, NULL);
    dhcp_broker_init(&db, 0x12345678u);
    check("tx DISCOVER", dhcp_tx_discover(&db, &ns) == 0 && last_tx_len >= 342u);

    plen = build_dhcp_reply(pkt, 0x12345678u, mac, 2u, offer_ip, "panos38=10.25.48.100:5250");
    dhcp_broker_udp_rx(&db, &ns, srv_ip, 67u, 68u, pkt, plen);
    check("OFFER triggers REQUEST", db.state == DHCP_ST_REQUEST);

    plen = build_dhcp_reply(pkt, 0x12345678u, mac, 5u, offer_ip, "panos38=10.25.48.100:5250");
    dhcp_broker_udp_rx(&db, &ns, srv_ip, 67u, 68u, pkt, plen);
    check("ACK binds IP/mask/gw/dns",
          db.state == DHCP_ST_BOUND &&
          ns.local_ip[3] == 200 && ns.netmask[2] == 252 &&
          ns.gateway[3] == 1 && ns.dns_ip[3] == 2);
    check("ACK parses opt224",
          db.opt224_valid == 1u && db.broker_ip[3] == 100 && db.broker_port == 5250u);

    /* 3. UDP broker ALLOC -> OK PORT=2324 LU=WSC1U00 */
    check("tx ALLOC", broker_tx_alloc(&db, &ns, mac, 0u) == 0 && db.broker_state == BROKER_ST_WAITING);
    {
        const char *rsp = "OK PORT=2324 LU=WSC1U00 SLOT=0 TTL=60\n";
        dhcp_broker_udp_rx(&db, &ns, db.broker_ip, 5250u, BROKER_LOCAL_PORT,
                           (const uint8_t *)rsp, (uint16_t)strlen(rsp));
        check("broker allocates port 2324",
              db.broker_state == BROKER_ST_OK && db.alloc_port == 2324u &&
              strcmp(db.alloc_lu, "WSC1U00") == 0);
    }

    /* 4. DHCP ACK without Option 224 leaves opt224_valid == 0 (fallback) */
    dhcp_broker_init(&db, 0x87654321u);
    plen = build_dhcp_reply(pkt, 0x87654321u, mac, 2u, offer_ip, NULL);
    dhcp_broker_udp_rx(&db, &ns, srv_ip, 67u, 68u, pkt, plen);
    plen = build_dhcp_reply(pkt, 0x87654321u, mac, 5u, offer_ip, NULL);
    dhcp_broker_udp_rx(&db, &ns, srv_ip, 67u, 68u, pkt, plen);
    check("ACK without opt224 marks fallback", db.state == DHCP_ST_BOUND && db.opt224_valid == 0u);

    /* 5. net_next_hop same-subnet vs off-subnet */
    {
        uint8_t hop[4];
        uint8_t same_ip[4] = {10, 25, 48, 233};
        uint8_t far_ip[4]  = {192, 168, 99, 10};
        net_next_hop(&ns, same_ip, hop);
        check("next_hop same subnet direct", memcmp(hop, same_ip, 4) == 0);
        net_next_hop(&ns, far_ip, hop);
        check("next_hop off subnet gateway", memcmp(hop, ns.gateway, 4) == 0);
    }

    printf("Pano5250 DHCP/Broker test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
