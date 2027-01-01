/* SPDX-License-Identifier: MIT */
/* Pano5250 — Hardware MMIO Register Definitions */

#ifndef PANO5250_HW_H
#define PANO5250_HW_H

#include <stdint.h>

#define PANO5250_REG32(addr) (*(volatile uint32_t *)(uintptr_t)(addr))

/* Display Head 0 and Head 1 */
#define DISP0_BASE          0x10000000u
#define DISP1_BASE          0x10010000u
#define DISP_CTRL(base)     PANO5250_REG32((base) + 0x0000u)
#define DISP_CURSOR(base)   PANO5250_REG32((base) + 0x0004u)
#define DISP_SPLIT(base)    PANO5250_REG32((base) + 0x0008u)
#define DISP_STATUS(base)   PANO5250_REG32((base) + 0x000Cu)
#define DISP_MOUSE(base)    PANO5250_REG32((base) + 0x0010u)
#define DISP_MOUSE_EN       (1u << 16)
#define DISP_CELL_RAM(base) ((volatile uint32_t *)(uintptr_t)((base) + 0x4000u))

/* Display CTRL bits */
#define DISP_CTRL_TIMING_1680  (1u << 0)
#define DISP_CTRL_MODE_132     (1u << 1)
#define DISP_CTRL_PAL_SHIFT    2u
#define DISP_CTRL_SCANLINE     (1u << 4)
#define DISP_CTRL_OIA_RULE     (1u << 5)
#define DISP_CTRL_SPLIT_EN     (1u << 6)
#define DISP_CTRL_CURSOR_EN    (1u << 7)
#define DISP_CTRL_CURSOR_BLK   (1u << 8)
#define DISP_CTRL_CURSOR_BLINK (1u << 9)
#define DISP_CTRL_VMODE_SHIFT  10u
#define DISP_VMODE_1440X800    0u
#define DISP_VMODE_720X400     1u
#define DISP_VMODE_1280X960    2u
#define DISP_VMODE_640X480     3u

/* UART */
#define UART_BASE           0x20000000u
#define UART_TXDATA         PANO5250_REG32(UART_BASE + 0x00u)
#define UART_RXDATA         PANO5250_REG32(UART_BASE + 0x04u)
#define UART_STATUS         PANO5250_REG32(UART_BASE + 0x08u)
#define UART_DIV            PANO5250_REG32(UART_BASE + 0x0Cu)
#define UART_ST_TX_BUSY     (1u << 0)
#define UART_ST_RX_VALID    (1u << 1)

/* SPI Master */
#define SPI_BASE            0x20001000u
#define SPI_CTRL            PANO5250_REG32(SPI_BASE + 0x00u)
#define SPI_DATA            PANO5250_REG32(SPI_BASE + 0x04u)
#define SPI_STATUS          PANO5250_REG32(SPI_BASE + 0x08u)
#define SPI_DIV             PANO5250_REG32(SPI_BASE + 0x0Cu)
#define SPI_ST_BUSY         (1u << 0)

/* Timer & GPIO */
#define TIMER_BASE          0x20002000u
#define TIMER_CYCLES_LO     PANO5250_REG32(TIMER_BASE + 0x00u)
#define TIMER_CYCLES_HI     PANO5250_REG32(TIMER_BASE + 0x04u)
#define TIMER_GPIO_OUT      PANO5250_REG32(TIMER_BASE + 0x08u)
#define TIMER_GPIO_IN       PANO5250_REG32(TIMER_BASE + 0x0Cu)

/* Audio (M2) */
#define AUDIO_BASE          0x20003000u
#define AUDIO_CTRL          PANO5250_REG32(AUDIO_BASE + 0x00u)
#define AUDIO_TONE_DIV      PANO5250_REG32(AUDIO_BASE + 0x04u)
#define AUDIO_DURATION      PANO5250_REG32(AUDIO_BASE + 0x08u)
#define AUDIO_I2C_GPIO      PANO5250_REG32(AUDIO_BASE + 0x0Cu)

/* Ethernet MAC (M4 / H2 GMII+MII+MDIO) */
#define ETH_BASE            0x20004000u
#define ETH_CTRL            PANO5250_REG32(ETH_BASE + 0x00u)
#define ETH_STATUS          PANO5250_REG32(ETH_BASE + 0x04u)
#define ETH_TX_DATA         PANO5250_REG32(ETH_BASE + 0x08u)
#define ETH_TX_CTRL         PANO5250_REG32(ETH_BASE + 0x0Cu)
#define ETH_RX_DATA         PANO5250_REG32(ETH_BASE + 0x10u)
#define ETH_RX_LEN          PANO5250_REG32(ETH_BASE + 0x14u)
#define ETH_MDIO_CMD        PANO5250_REG32(ETH_BASE + 0x20u)
#define ETH_MDIO_STAT       PANO5250_REG32(ETH_BASE + 0x24u)
#define ETH_CTRL_TX_EN      (1u << 0)
#define ETH_CTRL_RX_EN      (1u << 1)
#define ETH_CTRL_LOOPBACK   (1u << 2)
#define ETH_CTRL_MII_MODE   (1u << 3)

/* Crypto Accelerator (M7: AES-128 & SHA-256) */
#define CRYPTO_BASE         0x20005000u
#define AES_KEY(i)          PANO5250_REG32(CRYPTO_BASE + 0x00u + ((uint32_t)(i) * 4u))
#define AES_IN(i)           PANO5250_REG32(CRYPTO_BASE + 0x10u + ((uint32_t)(i) * 4u))
#define AES_OUT(i)          PANO5250_REG32(CRYPTO_BASE + 0x20u + ((uint32_t)(i) * 4u))
#define AES_CTRL            PANO5250_REG32(CRYPTO_BASE + 0x30u)
#define SHA_MSG(i)          PANO5250_REG32(CRYPTO_BASE + 0x40u + ((uint32_t)(i) * 4u))
#define SHA_HASH(i)         PANO5250_REG32(CRYPTO_BASE + 0x80u + ((uint32_t)(i) * 4u))
#define SHA_CTRL            PANO5250_REG32(CRYPTO_BASE + 0xA0u)

/* USB Host (M3 bridge / H3 SMSC USB3300 ULPI 1.1 Host) */
#define USB_BASE            0x20006000u
#define USB_CTRL            PANO5250_REG32(USB_BASE + 0x00u)
#define USB_STATUS          PANO5250_REG32(USB_BASE + 0x04u)
#define USB_REG_CMD         PANO5250_REG32(USB_BASE + 0x08u)
#define USB_TX_DATA_BRIDGE  PANO5250_REG32(USB_BASE + 0x08u)
#define USB_XFER_CMD        PANO5250_REG32(USB_BASE + 0x0Cu)
#define USB_RX_DATA_BRIDGE  PANO5250_REG32(USB_BASE + 0x0Cu)
#define USB_TX_DATA         PANO5250_REG32(USB_BASE + 0x10u)
#define USB_RX_DATA         PANO5250_REG32(USB_BASE + 0x14u)
#define USB_RX_LEN          PANO5250_REG32(USB_BASE + 0x18u)
#define USB_DBG             PANO5250_REG32(USB_BASE + 0x1Cu)
#define USB_IPG             PANO5250_REG32(USB_BASE + 0x20u)
#define USB_TRACE           PANO5250_REG32(USB_BASE + 0x24u)
#define USB_DIAG2           PANO5250_REG32(USB_BASE + 0x28u)
#define USB_UCLK            PANO5250_REG32(USB_BASE + 0x2Cu)

#define USB_CTRL_PHY_RST    (1u << 0)
#define USB_CTRL_HUB_RST_N  (1u << 1)
#define USB_CTRL_SOF_EN     (1u << 2)
#define USB_CTRL_TX_CLEAR   (1u << 3)

#define USB_ST_XFER_BUSY    (1u << 0)
#define USB_ST_REG_BUSY     (1u << 1)
#define USB_ST_RES_SHIFT    2u
#define USB_ST_RES_MASK     (3u << 2)
#define USB_ST_CRC_ERR      (1u << 4)
#define USB_ST_PLL_LOCKED   (1u << 5)

/* NXP ISP1760BE 16-bit Async Parallel Host & SMSC USB2513 Hub (G1) */
#define ISP_USB_BASE          0x30000000u
#define USB_BRIDGE_CTRL       PANO5250_REG32(ISP_USB_BASE + 0x40000u)

/* Mobile LPDDR Controller CSR & 32 MB Data Window (G1) */
#define LPDDR_CSR_BASE        0x20007000u
#define LPDDR_CSR             PANO5250_REG32(LPDDR_CSR_BASE + 0x00u)
#define LPDDR_CSR_TAP_MASK    0x00000007u
#define LPDDR_CSR_INIT_DONE   (1u << 8)
#define LPDDR_CSR_READY       (1u << 9)
#define LPDDR_BASE            0x40000000u
#define LPDDR_SIZE            0x02000000u
#define USB_BRIDGE_STAT       PANO5250_REG32(ISP_USB_BASE + 0x40004u)
#define UHUB_I2C_OUT          PANO5250_REG32(ISP_USB_BASE + 0x40008u)
#define USB_BRIDGE_DCM_LOCKED (1u << 0)
#define UHUB_I2C_SCL_OE_N     (1u << 0)
#define UHUB_I2C_SDA_OE_N     (1u << 1)
#define GPIO_USB_RST_N        (1u << 4)
#define GPIO_UHUB_RST_N       (1u << 5)

#endif /* PANO5250_HW_H */
