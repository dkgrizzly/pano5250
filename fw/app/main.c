/* SPDX-License-Identifier: MIT */
/* Pano5250 — Integrated monolithic RV32IM terminal firmware (G2 / G2C / DZ22-2 / G1) */

#include <stddef.h>
#include "pano5250_hw.h"
#include "pano5250_ptcf.h"
#include "pano5250_ui.h"
#include "pano5250_ebcdic.h"
#include "pano5250_hid.h"
#include "pano5250_net.h"
#include "pano5250_sessions.h"
#include "pano5250_tn5250.h"
#include "pano5250_print.h"
#include "pano5250_tls.h"
#include "pano5250_llc2.h"
#include "pano5250_dlsw.h"
#include "pano5250_sna.h"

static ptcf_config_t   g_cfg;
static setup_ui_t      g_ui;
static net_stack_t     g_net;
static session_mgr_t   g_sessions;
static tn5250_client_t g_tn;
static scs_printer_t   g_pr;
static tls12_session_t g_tls;
static llc2_t          g_llc2;
static dlsw_t          g_dlsw;
static sna_ctrl_t      g_sna;
static pano5250_mouse_t g_mouse;
static uint16_t        g_fb_cells[4096];

static int eth_mmio_tx(void *ctx, const uint8_t *frame, uint16_t len)
{
    uint16_t i;
    (void)ctx;
    for (i = 0; i < len; i++) ETH_TX_DATA = frame[i];
    ETH_TX_CTRL = 1u;
    return 0;
}

static int tn_dummy_tx(void *ctx, const uint8_t *data, uint16_t len)
{
    (void)ctx; (void)data; (void)len;
    return 0;
}

static int llc2_raw_tx(void *ctx, const uint8_t *pdu, uint16_t len)
{
    (void)ctx;
    return net_tx_raw_l2(&g_net, g_cfg.profiles[0].remote_mac, pdu, len);
}

static void on_raw_l2(void *ctx, const uint8_t src[6], const uint8_t dst[6],
                      uint16_t len_field, const uint8_t *pay, uint16_t pay_len)
{
    (void)ctx; (void)src; (void)dst; (void)len_field;
    llc2_rx(&g_llc2, pay, pay_len);
}

static void sync_head_to_mmio(uint32_t base, uint16_t count)
{
    volatile uint32_t *ram = DISP_CELL_RAM(base);
    uint16_t i;
    for (i = 0; i < count; i++) ram[i] = g_fb_cells[i];
}

int main(void)
{
    uint8_t k[16] = {0};
    uint8_t iv[4] = {0};

    ptcf_set_defaults(&g_cfg);
    setup_ui_init(&g_ui);
    pano5250_mouse_init(&g_mouse);
    net_init(&g_net, g_cfg.mac_addr, g_cfg.static_ip, eth_mmio_tx, NULL);
    g_net.raw_l2_cb = on_raw_l2;

    session_mgr_init(&g_sessions, DS_MODEL_3488, (pano5250_cp_t)g_cfg.codepage);
    scs_print_init(&g_pr, (pano5250_cp_t)g_cfg.codepage,
                   (print_mode_t)g_cfg.profiles[0].print_mode,
                   g_cfg.profiles[0].print_queue, tn_dummy_tx, NULL);
    tn5250_init(&g_tn, &g_sessions.sessions[0], NULL,
                g_cfg.profiles[0].devname, "IBM-3488",
                pano5250_cp_ccsid((pano5250_cp_t)g_cfg.codepage), tn_dummy_tx, NULL);
    tls12_init(&g_tls, k, k, iv, iv);

    llc2_init(&g_llc2, g_cfg.profiles[0].local_sap, g_cfg.profiles[0].remote_sap,
              llc2_raw_tx, NULL);
    dlsw_init(&g_dlsw, DLSW_VER_V2, g_cfg.mac_addr, g_cfg.profiles[0].remote_mac,
              g_cfg.profiles[0].local_sap, g_cfg.profiles[0].remote_sap, tn_dummy_tx, NULL);
    sna_init(&g_sna, g_cfg.profiles[0].pu_type, g_cfg.profiles[0].idblk,
             g_cfg.profiles[0].idnum, g_cfg.profiles[0].max_btu,
             g_cfg.profiles[0].cp_name, &g_sessions.sessions[0], &g_pr, tn_dummy_tx, NULL);

    /* Render initial Setup screen to Head 0 */
    setup_ui_render(&g_ui, g_fb_cells);
    sync_head_to_mmio(DISP0_BASE, SETUP_ROWS * SETUP_COLS);

    /* Light green status LED */
    TIMER_GPIO_OUT = 0x02u;
    return 0;
}
