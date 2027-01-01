/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room PTCF configuration serializer and CRC-32 checker */

#include "pano5250_mem.h"
#include "pano5250_ptcf.h"

uint32_t ptcf_crc32(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t i, b;
    for (i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (b = 0; b < 8u; b++) {
            if (crc & 1u) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
    }
    return ~crc;
}

void ptcf_set_defaults(ptcf_config_t *cfg)
{
    uint32_t i;
    memset(cfg, 0, sizeof(*cfg));
    cfg->magic      = PTCF_MAGIC;
    cfg->version    = PTCF_VERSION;
    cfg->length     = (uint16_t)sizeof(*cfg);
    cfg->mac_addr[0] = 0x02u;
    cfg->mac_addr[1] = 0x52u;
    cfg->mac_addr[2] = 0x50u;
    cfg->mac_addr[3] = 0x00u;
    cfg->mac_addr[4] = 0x00u;
    cfg->mac_addr[5] = 0xF6u;
    cfg->use_dhcp    = 1u;
    cfg->static_ip[0] = 10u; cfg->static_ip[1] = 25u; cfg->static_ip[2] = 50u; cfg->static_ip[3] = 246u;
    cfg->netmask[0]   = 255u; cfg->netmask[1] = 255u; cfg->netmask[2] = 252u; cfg->netmask[3] = 0u;
    cfg->gateway[0]   = 10u; cfg->gateway[1] = 25u; cfg->gateway[2] = 48u; cfg->gateway[3] = 1u;
    cfg->dns_ip[0]    = 10u; cfg->dns_ip[1] = 25u; cfg->dns_ip[2] = 48u; cfg->dns_ip[3] = 1u;
    cfg->keyclick     = 1u;
    cfg->debug_oia    = 0u;
    cfg->cursor_blk   = 0u;

    for (i = 0; i < PTCF_MAX_PROFILES; i++) {
        cfg->profiles[i].local_sap       = 0x04u;
        cfg->profiles[i].remote_sap      = 0x04u;
        cfg->profiles[i].host_ip[0]      = 10u;
        cfg->profiles[i].host_ip[1]      = 25u;
        cfg->profiles[i].host_ip[2]      = 50u;
        cfg->profiles[i].host_ip[3]      = 111u;
        cfg->profiles[i].host_port       = (i == 0u) ? 2323u : 5250u;
        cfg->profiles[i].max_btu         = 1033u;
        cfg->profiles[i].pu_type         = 1u; /* PU 2.1 */
        cfg->profiles[i].active_initiate = 1u;
        cfg->profiles[i].idblk           = 0x056u;
        cfg->profiles[i].idnum           = 0x00001u + i;
        cfg->profiles[i].print_port      = 515u;
        memcpy(cfg->profiles[i].print_queue, "lp", 3);
    }
    cfg->profiles[0].enabled = 1u;
    memcpy(cfg->profiles[0].devname, "CON00", 6);
    memcpy(cfg->profiles[0].cp_name, "PANO5250", 9);
    for (i = 1u; i < 4u; i++) {
        cfg->profiles[i].enabled = 1u;
        memcpy(cfg->profiles[i].devname, "DSP00", 6);
        cfg->profiles[i].devname[4] = (char)('1' + i);
        memcpy(cfg->profiles[i].cp_name, "PANO5250", 9);
    }
    cfg->profiles[4].enabled    = 0u;
    cfg->profiles[4].is_printer = 1u;
    cfg->profiles[4].host_port  = 5250u;
    cfg->profiles[4].print_mode = 0u;
    cfg->profiles[4].print_port = 515u;
    memcpy(cfg->profiles[4].devname, "PRT01", 6);
    memcpy(cfg->profiles[4].cp_name, "PANO5250", 9);
    memcpy(cfg->profiles[4].print_queue, "lp", 3);
}

uint32_t ptcf_serialize(const ptcf_config_t *cfg, uint8_t *out, uint32_t out_max)
{
    ptcf_config_t tmp;
    uint32_t sz = (uint32_t)sizeof(ptcf_config_t);
    if (out_max < sz) return 0u;
    tmp = *cfg;
    tmp.magic   = PTCF_MAGIC;
    tmp.version = PTCF_VERSION;
    tmp.length  = (uint16_t)sz;
    tmp.crc32   = ptcf_crc32((const uint8_t *)&tmp, sz - 4u);
    memcpy(out, &tmp, sz);
    return sz;
}

int ptcf_deserialize(ptcf_config_t *cfg, const uint8_t *in, uint32_t in_len)
{
    ptcf_config_t tmp;
    uint32_t sz = (uint32_t)sizeof(ptcf_config_t);
    uint32_t calc;
    if (in_len < sz) return -1;
    memcpy(&tmp, in, sz);
    if (tmp.magic != PTCF_MAGIC) return -2;
    if (tmp.version != PTCF_VERSION) return -3;
    if (tmp.length != (uint16_t)sz) return -4;
    calc = ptcf_crc32((const uint8_t *)&tmp, sz - 4u);
    if (calc != tmp.crc32) return -5;
    *cfg = tmp;
    return 0;
}
