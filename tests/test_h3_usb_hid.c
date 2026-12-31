/* SPDX-License-Identifier: MIT */
/* Pano5250 — Host unit test for H3 USB2514 Hub + Composite HID + 5250 MDT flow */

#include <stdio.h>
#include <string.h>
#include "pano5250_usb_host.h"
#include "pano5250_hid.h"
#include "pano5250_ds5250.h"
#include "pano5250_ebcdic.h"

/* Simulated USB2514 Hub (addr 1) + Composite pico-hid (port 1, FS) + LS KBD (port 2) */
static uint8_t sim_regs[64];
static uint8_t sim_hub_addr = 0u;
static uint8_t sim_p1_addr  = 0u;
static uint8_t sim_p2_addr  = 0u;
static uint8_t sim_p1_reset = 0u;
static uint8_t sim_p2_reset = 0u;
static uint8_t sim_p1_boot  = 0u;
static uint8_t sim_p1_mouse_boot = 0u;
static uint8_t sim_p2_boot  = 0u;
static uint8_t sim_ls_seen  = 0u;
static uint8_t sim_last_setup[8];
static uint8_t sim_ctrl_resp[256];
static uint16_t sim_ctrl_len = 0u;
static uint16_t sim_ctrl_off = 0u;
static int sim_key_stage = 0;

static const uint8_t hub_dev_desc[18] = {
    18, 1, 0x00, 0x02, 0x09, 0x00, 0x01, 64, 0x24, 0x04, 0x14, 0x25, 0, 1, 0, 0, 0, 1
};
static const uint8_t hub_class_desc[9] = {9, 0x29, 4, 0, 0, 50, 0, 0, 0};

static const uint8_t hid_dev_desc[18] = {
    18, 1, 0x00, 0x02, 0x00, 0x00, 0x00, 8, 0x8A, 0x2E, 0xC7, 0x10, 0, 1, 0, 0, 0, 1
};

/* Composite config: IF0 Boot KBD (EP1 IN), IF1 Boot Mouse (EP2 IN) */
static const uint8_t comp_cfg[59] = {
    9, 2, 59, 0, 2, 1, 0, 0xA0, 50,
    9, 4, 0, 0, 1, 3, 1, 1, 0,
    9, 0x21, 0x11, 0x01, 0, 1, 0x22, 63, 0,
    7, 5, 0x81, 3, 8, 0, 2,
    9, 4, 1, 0, 1, 3, 1, 2, 0,
    9, 0x21, 0x11, 0x01, 0, 1, 0x22, 50, 0,
    7, 5, 0x82, 3, 8, 0, 2
};

/* Single-interface LS KBD config (EP1 IN) */
static const uint8_t ls_cfg[34] = {
    9, 2, 34, 0, 1, 1, 0, 0xA0, 50,
    9, 4, 0, 0, 1, 3, 1, 1, 0,
    9, 0x21, 0x11, 0x01, 0, 1, 0x22, 63, 0,
    7, 5, 0x81, 3, 8, 0, 10
};

static uint8_t sim_reg_rd(void *ctx, uint8_t reg) { (void)ctx; return sim_regs[reg & 63u]; }
static void    sim_reg_wr(void *ctx, uint8_t reg, uint8_t val)
{
    (void)ctx;
    sim_regs[reg & 63u] = val;
    if (reg == 0x04u && val == 0x47u) sim_ls_seen = 1u;
}
static void    sim_delay(void *ctx, uint32_t ms) { (void)ctx; (void)ms; }
static void    sim_set_ctrl(void *ctx, uint32_t c) { (void)ctx; (void)c; }
static uint32_t sim_get_stat(void *ctx) { (void)ctx; return (1u << 5); } /* PLL locked */

static uint8_t sim_xfer(void *ctx, uint8_t ls, uint8_t tok, uint8_t dpid,
                        uint8_t addr, uint8_t ep, const uint8_t *tx, uint8_t tx_len,
                        uint8_t *rx, uint8_t *rx_len)
{
    (void)ctx; (void)ls; (void)dpid; (void)tx_len;
    if (rx_len) *rx_len = 0u;

    if (tok == USB_PID_SETUP) {
        memcpy(sim_last_setup, tx, 8);
        sim_ctrl_len = 0u;
        sim_ctrl_off = 0u;
        uint8_t bm = tx[0], req = tx[1];
        uint16_t val = (uint16_t)(tx[2] | (tx[3] << 8));
        uint16_t idx = (uint16_t)(tx[4] | (tx[5] << 8));
        if (addr == 0u && req == 6u && (val >> 8) == 1u) {
            const uint8_t *d = (sim_hub_addr == 0u) ? hub_dev_desc : hid_dev_desc;
            memcpy(sim_ctrl_resp, d, 18); sim_ctrl_len = 18;
        } else if (addr == 0u && req == 5u) {
            if (sim_hub_addr == 0u) sim_hub_addr = (uint8_t)val;
            else if (sim_p1_addr == 0u) sim_p1_addr = (uint8_t)val;
            else sim_p2_addr = (uint8_t)val;
        } else if (addr == sim_hub_addr && bm == 0xA0u && req == 6u && (val >> 8) == 0x29u) {
            memcpy(sim_ctrl_resp, hub_class_desc, 9); sim_ctrl_len = 9;
        } else if (addr == sim_hub_addr && bm == 0xA3u && req == 0u) {
            uint16_t ps = 0x0100u; /* power */
            if (idx == 1u) ps |= 0x0001u | (sim_p1_reset ? 0x0002u : 0u);
            if (idx == 2u) ps |= 0x0201u | (sim_p2_reset ? 0x0002u : 0u); /* LS! */
            sim_ctrl_resp[0] = (uint8_t)(ps & 0xFFu);
            sim_ctrl_resp[1] = (uint8_t)(ps >> 8);
            sim_ctrl_resp[2] = 0u;
            sim_ctrl_resp[3] = 0u;
            sim_ctrl_len = 4u;
        } else if (addr == sim_hub_addr && bm == 0x23u && req == 3u && val == 4u) {
            if (idx == 1u) sim_p1_reset = 1u;
            if (idx == 2u) sim_p2_reset = 1u;
        } else if ((addr == sim_p1_addr || addr == sim_p2_addr) && req == 6u && (val >> 8) == 2u) {
            if (addr == sim_p1_addr) { memcpy(sim_ctrl_resp, comp_cfg, sizeof(comp_cfg)); sim_ctrl_len = sizeof(comp_cfg); }
            else                     { memcpy(sim_ctrl_resp, ls_cfg, sizeof(ls_cfg)); sim_ctrl_len = sizeof(ls_cfg); }
        } else if (req == 11u && val == 0u) {
            if (addr == sim_p1_addr && idx == 0u) sim_p1_boot = 1u;
            if (addr == sim_p1_addr && idx == 1u) sim_p1_mouse_boot = 1u;
            if (addr == sim_p2_addr && idx == 0u) sim_p2_boot = 1u;
        }
        return USB_RES_ACK;
    }

    if (tok == USB_PID_IN && ep == 0u) {
        if (sim_ctrl_off < sim_ctrl_len) {
            uint16_t n = (uint16_t)(sim_ctrl_len - sim_ctrl_off);
            if (n > 8u) n = 8u;
            memcpy(rx, sim_ctrl_resp + sim_ctrl_off, n);
            sim_ctrl_off = (uint16_t)(sim_ctrl_off + n);
            *rx_len = (uint8_t)n;
        }
        return USB_RES_ACK;
    }

    if (tok == USB_PID_OUT && ep == 0u) {
        return USB_RES_ACK;
    }

    /* HID Interrupt IN endpoints */
    if (tok == USB_PID_IN && addr == sim_p1_addr && ep == 1u) {
        memset(rx, 0, 8);
        if (sim_key_stage == 0) { rx[2] = 0x21u; sim_key_stage = 1; *rx_len = 8u; return USB_RES_ACK; } /* '4' */
        if (sim_key_stage == 1) { sim_key_stage = 2; *rx_len = 8u; return USB_RES_ACK; } /* release */
        if (sim_key_stage == 2) { rx[2] = 0x28u; sim_key_stage = 3; *rx_len = 8u; return USB_RES_ACK; } /* Enter */
        return USB_RES_NAK;
    }
    if (tok == USB_PID_IN && addr == sim_p1_addr && ep == 2u) {
        rx[0] = 0x01u; rx[1] = 16; rx[2] = 0; *rx_len = 3u;
        return USB_RES_ACK;
    }
    return USB_RES_NAK;
}

static ds5250_t g_ds;
static uint8_t  g_mdt[64];
static int      g_mdt_len = 0;
static int      g_keys = 0;
static int      g_mouse = 0;

static void on_key(void *ctx, uint8_t mods, uint8_t usage)
{
    pano5250_key_event_t ev = pano5250_hid_translate(0u, mods, usage);
    int n;
    (void)ctx;
    g_keys++;
    n = ds5250_handle_key(&g_ds, ev, g_mdt, sizeof(g_mdt));
    if (n > 0) g_mdt_len = n;
}

static void on_mouse(void *ctx, int8_t dx, int8_t dy, uint8_t btn)
{
    (void)ctx; (void)dx; (void)dy; (void)btn;
    g_mouse++;
}

int main(void)
{
    usb_hal_t hal = {sim_reg_rd, sim_reg_wr, sim_xfer, sim_delay, sim_set_ctrl, sim_get_stat, NULL, NULL, NULL, NULL, NULL};
    usb_host_t host;
    int fails = 0;

    /* Put one input field at (1,1) len 4 on ds5250 */
    static const uint8_t wtd[] = {
        0x04, 0x11, 0x00, 0x00, 0x11, 0x01, 0x01,
        0x1D, 0x40, 0x00, 0x24, 0x00, 0x04, 0x13, 0x01, 0x02
    };
    ds5250_init(&g_ds, DS_MODEL_3179_2, CP_037);
    ds5250_process(&g_ds, wtd, sizeof(wtd));

    memset(sim_regs, 0, sizeof(sim_regs));
    sim_regs[0] = 0x24u; sim_regs[1] = 0x04u; /* SMSC VID */
    sim_regs[2] = 0x07u; sim_regs[3] = 0x00u; /* USB3300 PID */

    if (usb_host_init(&host, &hal, on_key, on_mouse, NULL) != 0) {
        fprintf(stderr, "FAIL: usb_host_init\n"); return 1;
    }
    if (!host.phy_ok || !host.hub_ok || host.hub_ports != 4u) {
        fprintf(stderr, "FAIL: phy=%u hub=%u ports=%u\n", host.phy_ok, host.hub_ok, host.hub_ports); fails++;
    }
    if (host.kbd_count != 2u || host.mouse_count != 1u) {
        fprintf(stderr, "FAIL: kbd=%u mouse=%u (exp 2,1)\n", host.kbd_count, host.mouse_count); fails++;
    }
    if (!sim_p1_boot || !sim_p1_mouse_boot || !sim_p2_boot || !sim_ls_seen) {
        fprintf(stderr, "FAIL: boot p1k=%u p1m=%u p2k=%u ls=%u\n",
                sim_p1_boot, sim_p1_mouse_boot, sim_p2_boot, sim_ls_seen); fails++;
    }

    /* Poll 3 times: '4' press, release, Enter press */
    usb_host_poll(&host, 10u);
    usb_host_poll(&host, 20u);
    usb_host_poll(&host, 30u);

    if (g_keys != 2 || g_mouse < 1) {
        fprintf(stderr, "FAIL: keys=%d mouse=%d\n", g_keys, g_mouse); fails++;
    }
    /* Verify 5250 MDT reply contains AID Enter (0xF1) and EBCDIC '4' (0xF4) */
    if (g_mdt_len < 7 || g_mdt[2] != 0xF1u || g_mdt[6] != 0xF4u) {
        fprintf(stderr, "FAIL: mdt_len=%d aid=%02x b6=%02x\n", g_mdt_len, g_mdt[2], g_mdt[6]); fails++;
    }

    printf("Pano5250 H3 USB Hub/HID/5250 test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
