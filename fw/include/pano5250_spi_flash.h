/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room SPI flash (M25P80 / W25Qxx) PTCF persistence API */

#ifndef PANO5250_SPI_FLASH_H
#define PANO5250_SPI_FLASH_H

#include <stdint.h>
#include "pano5250_ptcf.h"

#define G1_PTCF_FLASH_OFFSET 0x000F0000u

void spi_flash_wakeup(void);
void spi_flash_read(uint32_t addr, uint8_t *dst, uint32_t len);
int  spi_flash_load_ptcf(uint32_t offset, ptcf_config_t *cfg, uint8_t *scratch, uint32_t scratch_sz);
int  spi_flash_save_ptcf(uint32_t offset, const ptcf_config_t *cfg, uint8_t *scratch, uint32_t scratch_sz);

#endif /* PANO5250_SPI_FLASH_H */
