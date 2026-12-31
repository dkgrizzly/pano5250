/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room RFC 2131 DHCP client (Option 224) & UDP 5250 broker */

#ifndef PANO5250_DHCP_H
#define PANO5250_DHCP_H

#include <stdint.h>
#include "pano5250_net.h"

#define DHCP_OPT_PANOS38    224u
#define DHCP_CLIENT_PORT    68u
#define DHCP_SERVER_PORT    67u
#define BROKER_LOCAL_PORT   40526u
#define BROKER_DEFAULT_PORT 5250u

typedef enum {
    DHCP_ST_IDLE = 0,
    DHCP_ST_DISCOVER,
    DHCP_ST_REQUEST,
    DHCP_ST_BOUND
} dhcp_state_t;

typedef enum {
    BROKER_ST_IDLE = 0,
    BROKER_ST_WAITING,
    BROKER_ST_OK,
    BROKER_ST_FAIL
} broker_state_t;

typedef struct {
    dhcp_state_t   state;
    uint32_t       xid;
    uint8_t        retries;
    uint8_t        offer_ip[4];
    uint8_t        server_ip[4];
    uint8_t        assigned_ip[4];
    uint8_t        netmask[4];
    uint8_t        gateway[4];
    uint8_t        dns_ip[4];
    uint32_t       lease_sec;

    /* Option 224: "panos38=<host>:<port>" */
    uint8_t        opt224_valid;
    uint8_t        broker_ip[4];
    uint16_t       broker_port;

    /* UDP session broker state */
    broker_state_t broker_state;
    uint8_t        broker_retries;
    uint16_t       alloc_port;
    char           alloc_lu[12];
} dhcp_broker_t;

void dhcp_broker_init(dhcp_broker_t *db, uint32_t xid);
int  dhcp_parse_opt224(const uint8_t *val, uint8_t len, uint8_t ip_out[4], uint16_t *port_out);
int  dhcp_tx_discover(dhcp_broker_t *db, net_stack_t *ns);
int  dhcp_tx_request(dhcp_broker_t *db, net_stack_t *ns);
int  broker_tx_alloc(dhcp_broker_t *db, net_stack_t *ns, const uint8_t dst_mac[6], uint8_t slot);
void dhcp_broker_udp_rx(dhcp_broker_t *db, net_stack_t *ns,
                        const uint8_t src_ip[4], uint16_t src_port, uint16_t dst_port,
                        const uint8_t *data, uint16_t len);

#endif /* PANO5250_DHCP_H */
