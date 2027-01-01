/* SPDX-License-Identifier: MIT */
/* Pano5250 — PTCF-compatible SPI flash configuration format */

#ifndef PANO5250_PTCF_H
#define PANO5250_PTCF_H

#include <stdint.h>

#define PTCF_MAGIC        0x46435450u /* "PTCF" little-endian */
#define PTCF_VERSION      1u
#define PTCF_MAX_PROFILES 8u

typedef enum {
    XPORT_TN5250E  = 0,
    XPORT_TN5250S  = 1,
    XPORT_DLSW     = 2,
    XPORT_RAW_LLC2 = 3
} ptcf_xport_t;

typedef struct {
    uint8_t  enabled;
    uint8_t  xport;           /* ptcf_xport_t */
    uint8_t  is_printer;      /* 0=display, 1=IBM-3812-1 / LU1/4 */
    uint8_t  pu_type;         /* 0=PU 2.0 (XID0), 1=PU 2.1 (XID3) */
    uint8_t  active_initiate; /* 0=passive host-init, 1=active outbound */
    uint8_t  local_sap;       /* default 0x04 */
    uint8_t  remote_sap;      /* default 0x04 */
    uint8_t  host_ip[4];
    uint16_t host_port;       /* 23, 992, 2065, 2067 */
    uint16_t max_btu;         /* 521, 1033, 2057 */
    uint16_t idblk;           /* 12-bit SNA IDBLK */
    uint32_t idnum;           /* 20-bit SNA IDNUM */
    uint8_t  remote_mac[6];
    char     devname[12];
    char     cp_name[10];
    uint8_t  print_mode;      /* 0=LPR 515, 1=raw TCP 9100 */
    uint8_t  print_ip[4];
    uint16_t print_port;
    char     print_queue[16];
} ptcf_profile_t;

typedef struct {
    uint32_t       magic;
    uint16_t       version;
    uint16_t       length;
    uint8_t        mac_addr[6];
    uint8_t        use_dhcp;
    uint8_t        palette;
    uint8_t        static_ip[4];
    uint8_t        netmask[4];
    uint8_t        gateway[4];
    uint8_t        dns_ip[4];
    uint8_t        scanlines;
    uint8_t        mode_132;
    uint8_t        kbd_122;
    uint8_t        codepage;
    uint8_t        keyclick;
    uint8_t        debug_oia;
    uint8_t        cursor_blk;
    uint8_t        reserved; /* bitmask of per-profile 27x132 mode (bit i = profiles[i]) */
    ptcf_profile_t profiles[PTCF_MAX_PROFILES];
    uint32_t       crc32;
} ptcf_config_t;

#define PTCF_VMODE_GET(cfg)    (((cfg)->palette >> 2) & 3u)
#define PTCF_VMODE_SET(cfg, m) do { \
    (cfg)->palette = (uint8_t)(((cfg)->palette & 0xF3u) | (((uint8_t)(m) & 3u) << 2)); \
} while (0)

#define PTCF_PROF_132_GET(cfg, idx) (((cfg)->reserved >> ((idx) & 7u)) & 1u)
#define PTCF_PROF_132_SET(cfg, idx, val) do { \
    uint8_t _b = (uint8_t)(1u << ((idx) & 7u)); \
    if (val) (cfg)->reserved = (uint8_t)((cfg)->reserved | _b); \
    else     (cfg)->reserved = (uint8_t)((cfg)->reserved & (uint8_t)~_b); \
} while (0)

uint32_t ptcf_crc32(const uint8_t *data, uint32_t len);
void ptcf_set_defaults(ptcf_config_t *cfg);
uint32_t ptcf_serialize(const ptcf_config_t *cfg, uint8_t *out, uint32_t out_max);
int ptcf_deserialize(ptcf_config_t *cfg, const uint8_t *in, uint32_t in_len);

#endif /* PANO5250_PTCF_H */
