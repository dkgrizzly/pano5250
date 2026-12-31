/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room Mode-0 SPI flash driver for PTCF config storage */

#include "pano5250_hw.h"
#include "pano5250_mem.h"
#include "pano5250_spi_flash.h"

static inline uint8_t spi_xfer(uint8_t v)
{
    uint32_t lim = 100000u;
    SPI_DATA = (uint32_t)v;
    while ((SPI_STATUS & SPI_ST_BUSY) && (--lim != 0u)) {
    }
    return (uint8_t)(SPI_DATA & 0xFFu);
}

static inline void spi_cs_low(void)
{
    SPI_DIV  = 1u;
    SPI_CTRL = 0u;
}

static inline void spi_cs_high(void)
{
    SPI_CTRL = 1u;
}

static void spi_write_enable(void)
{
    spi_cs_low();
    (void)spi_xfer(0x06u); /* WREN */
    spi_cs_high();
}

static int spi_wait_wip(uint32_t max_polls)
{
    uint32_t i;
    for (i = 0u; i < max_polls; i++) {
        uint8_t sr;
        spi_cs_low();
        (void)spi_xfer(0x05u); /* RDSR */
        sr = spi_xfer(0xFFu);
        spi_cs_high();
        if ((sr & 0x01u) == 0u) return 0;
    }
    return -1;
}

void spi_flash_wakeup(void)
{
    uint32_t i;
    spi_cs_low();
    (void)spi_xfer(0xABu); /* Release from deep power-down */
    (void)spi_xfer(0x00u);
    (void)spi_xfer(0x00u);
    (void)spi_xfer(0x00u);
    (void)spi_xfer(0xFFu);
    spi_cs_high();
    for (i = 0u; i < 2000u; i++) {
    }
}

void spi_flash_read(uint32_t addr, uint8_t *dst, uint32_t len)
{
    uint32_t i;
    spi_cs_low();
    (void)spi_xfer(0x03u); /* READ */
    (void)spi_xfer((uint8_t)(addr >> 16));
    (void)spi_xfer((uint8_t)(addr >> 8));
    (void)spi_xfer((uint8_t)(addr & 0xFFu));
    for (i = 0u; i < len; i++) {
        dst[i] = spi_xfer(0xFFu);
    }
    spi_cs_high();
}

int spi_flash_load_ptcf(uint32_t offset, ptcf_config_t *cfg, uint8_t *scratch, uint32_t scratch_sz)
{
    uint32_t sz = (uint32_t)sizeof(ptcf_config_t);
    if (!scratch || scratch_sz < sz) return -1;
    spi_flash_wakeup();
    spi_flash_read(offset, scratch, sz);
    return ptcf_deserialize(cfg, scratch, sz);
}

int spi_flash_save_ptcf(uint32_t offset, const ptcf_config_t *cfg, uint8_t *scratch, uint32_t scratch_sz)
{
    uint32_t sz = ptcf_serialize(cfg, scratch, scratch_sz);
    uint32_t pos = 0u;
    ptcf_config_t check;
    if (sz == 0u) return -1;

    spi_flash_wakeup();

    /* Erase 64 KB sector */
    spi_write_enable();
    spi_cs_low();
    (void)spi_xfer(0xD8u); /* SE */
    (void)spi_xfer((uint8_t)(offset >> 16));
    (void)spi_xfer((uint8_t)(offset >> 8));
    (void)spi_xfer((uint8_t)(offset & 0xFFu));
    spi_cs_high();
    if (spi_wait_wip(500000u) != 0) return -2;

    /* Program in 256-byte pages */
    while (pos < sz) {
        uint32_t page_rem = 256u - ((offset + pos) & 0xFFu);
        uint32_t chunk = (sz - pos < page_rem) ? (sz - pos) : page_rem;
        uint32_t addr = offset + pos;
        uint32_t k;

        spi_write_enable();
        spi_cs_low();
        (void)spi_xfer(0x02u); /* PP */
        (void)spi_xfer((uint8_t)(addr >> 16));
        (void)spi_xfer((uint8_t)(addr >> 8));
        (void)spi_xfer((uint8_t)(addr & 0xFFu));
        for (k = 0u; k < chunk; k++) {
            (void)spi_xfer(scratch[pos + k]);
        }
        spi_cs_high();
        if (spi_wait_wip(200000u) != 0) return -3;
        pos += chunk;
    }

    /* Readback verify CRC */
    spi_flash_read(offset, scratch, sz);
    if (ptcf_deserialize(&check, scratch, sz) != 0) return -4;
    return 0;
}
