/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room SMSC USB3300 + USB2514 Hub & HID Boot Driver */

#include "pano5250_mem.h"
#include "pano5250_usb_host.h"

/* ULPI registers */
#define ULPI_VID_LO    0x00u
#define ULPI_VID_HI    0x01u
#define ULPI_PID_LO    0x02u
#define ULPI_PID_HI    0x03u
#define ULPI_FUNC_CTRL 0x04u
#define ULPI_OTG_CTRL  0x0Au

/* USB3300 FuncCtrl values */
#define FUNC_FS_HOST   0x45u /* SuspendM=1, TermSelect=1, Xcvr=01 (FS) */
#define FUNC_LS_PRE    0x47u /* SuspendM=1, TermSelect=1, Xcvr=11 (LS via FS hub PRE) */
#define FUNC_BUS_RST   0x50u /* SuspendM=1, OpMode=10, TermSelect=0, Xcvr=00 (SE0 reset) */

/* USB_CTRL bits */
#define UCTRL_PHY_RST   (1u << 0)
#define UCTRL_HUB_RST_N (1u << 1)
#define UCTRL_SOF_EN    (1u << 2)

/* USB_STATUS bits */
#define UST_PLL_LOCKED  (1u << 5)

/* Hub class feature selectors */
#define HUB_FEAT_PORT_ENABLE 1u
#define HUB_FEAT_PORT_RESET  4u
#define HUB_FEAT_PORT_POWER  8u
#define HUB_FEAT_C_PORT_CONN 16u
#define HUB_FEAT_C_PORT_RST  20u

static void set_speed_mode(usb_host_t *h, uint8_t ls)
{
    if (h->cur_ls_mode != ls) {
        h->cur_ls_mode = ls;
        h->hal.reg_wr(h->hal.ctx, ULPI_FUNC_CTRL, ls ? FUNC_LS_PRE : FUNC_FS_HOST);
    }
}

static uint8_t xfer_retry(usb_host_t *h, uint8_t ls, uint8_t tok, uint8_t dpid,
                          uint8_t addr, uint8_t ep, const uint8_t *tx, uint8_t tx_len,
                          uint8_t *rx, uint8_t *rx_len, int retries)
{
    int i;
    uint8_t res = USB_RES_ERR;
    set_speed_mode(h, ls);
    for (i = 0; i < retries; i++) {
        res = h->hal.xfer(h->hal.ctx, ls, tok, dpid, addr, ep, tx, tx_len, rx, rx_len);
        if (res == USB_RES_ACK || res == USB_RES_STALL) return res;
        if (res == USB_RES_NAK) {
            h->hal.delay_ms(h->hal.ctx, 1u);
            continue;
        }
        h->hal.delay_ms(h->hal.ctx, 1u);
    }
    return res;
}

static int usb_control(usb_host_t *h, uint8_t ls, uint8_t addr,
                       uint8_t bmReq, uint8_t bReq, uint16_t wVal, uint16_t wIdx,
                       uint16_t wLen, uint8_t *data_in, uint16_t *got_out)
{
    uint8_t setup[8];
    uint8_t rx[64];
    uint8_t rlen = 0u;
    uint8_t res;
    uint16_t total = 0u;
    uint8_t dpid = USB_PID_DATA1;

    setup[0] = bmReq;
    setup[1] = bReq;
    setup[2] = (uint8_t)(wVal & 0xFFu);
    setup[3] = (uint8_t)(wVal >> 8);
    setup[4] = (uint8_t)(wIdx & 0xFFu);
    setup[5] = (uint8_t)(wIdx >> 8);
    setup[6] = (uint8_t)(wLen & 0xFFu);
    setup[7] = (uint8_t)(wLen >> 8);
    h->last_ctrl_fail = 0u;

    res = xfer_retry(h, ls, USB_PID_SETUP, USB_PID_DATA0, addr, 0u, setup, 8u, NULL, NULL, 8);
    if (res != USB_RES_ACK) {
        h->last_ctrl_fail = (uint8_t)(0x10u | (res & 0x0Fu));
        return -1;
    }

    if (wLen > 0u && (bmReq & 0x80u)) {
        while (total < wLen) {
            rlen = 0u;
            res = xfer_retry(h, ls, USB_PID_IN, dpid, addr, 0u, NULL, 0u, rx, &rlen, 25);
            if (res != USB_RES_ACK) {
                h->last_ctrl_fail = (uint8_t)(0x20u | (res & 0x0Fu));
                return -1;
            }
            if (data_in && rlen > 0u) {
                uint16_t copy = rlen;
                if (total + copy > wLen) copy = (uint16_t)(wLen - total);
                memcpy(data_in + total, rx, copy);
            }
            total = (uint16_t)(total + rlen);
            dpid = (dpid == USB_PID_DATA1) ? USB_PID_DATA0 : USB_PID_DATA1;
            if (rlen < 8u) break; /* short packet ends data stage */
        }
        if (got_out) *got_out = total;
        /* Status stage: OUT ZLP (DATA1) */
        res = xfer_retry(h, ls, USB_PID_OUT, USB_PID_DATA1, addr, 0u, NULL, 0u, NULL, NULL, 12);
        if (res != USB_RES_ACK) {
            h->last_ctrl_fail = (uint8_t)(0x30u | (res & 0x0Fu));
            return -1;
        }
        return 0;
    }

    /* No data stage: Status stage is IN ZLP (DATA1) */
    res = xfer_retry(h, ls, USB_PID_IN, USB_PID_DATA1, addr, 0u, NULL, 0u, rx, &rlen, 25);
    if (res != USB_RES_ACK) {
        h->last_ctrl_fail = (uint8_t)(0x40u | (res & 0x0Fu));
        return -1;
    }
    return 0;
}

static void snap_fail_dbg(usb_host_t *h, uint8_t port)
{
    uint16_t hi = h->hal.get_dbg ? (uint16_t)(h->hal.get_dbg(h->hal.ctx) >> 16) : 0u;
    h->dbg_fail_ctrl = h->last_ctrl_fail;
    h->dbg_fail_usb  = hi;
    if (port <= USB_MAX_HUB_PORTS) {
        h->port_usb_hi[port] = hi;
        h->port_trace[port]  = h->hal.get_trace ? h->hal.get_trace(h->hal.ctx) : 0u;
        h->port_diag2[port]  = h->hal.get_diag2 ? h->hal.get_diag2(h->hal.ctx) : 0u;
    }
}

static void recount_eps(usb_host_t *h)
{
    int i;
    h->kbd_count = 0u;
    h->mouse_count = 0u;
    for (i = 0; i < USB_MAX_HID_EPS; i++) {
        if (h->eps[i].active) {
            if (h->eps[i].kind == USB_HID_KBD)   h->kbd_count++;
            if (h->eps[i].kind == USB_HID_MOUSE) h->mouse_count++;
        }
    }
}

static void drop_port_eps(usb_host_t *h, uint8_t port)
{
    int i;
    for (i = 0; i < USB_MAX_HID_EPS; i++) {
        if (h->eps[i].active && h->eps[i].hub_port == port) {
            memset(&h->eps[i], 0, sizeof(h->eps[i]));
        }
    }
    recount_eps(h);
}

static int add_hid_ep(usb_host_t *h, uint8_t port, uint8_t addr, uint8_t ep_num,
                      uint8_t max_pkt, uint8_t ls, usb_hid_kind_t kind)
{
    int i;
    for (i = 0; i < USB_MAX_HID_EPS; i++) {
        if (!h->eps[i].active) {
            memset(&h->eps[i], 0, sizeof(h->eps[i]));
            h->eps[i].active    = 1u;
            h->eps[i].hub_port  = port;
            h->eps[i].dev_addr  = addr;
            h->eps[i].ep_num    = ep_num;
            h->eps[i].max_pkt   = max_pkt ? max_pkt : 8u;
            h->eps[i].low_speed = ls;
            h->eps[i].kind      = kind;
            recount_eps(h);
            return 0;
        }
    }
    return -1;
}

static int enum_hid_device(usb_host_t *h, uint8_t port, uint8_t new_addr, uint8_t ls)
{
    uint8_t dev_desc[18];
    uint8_t cfg[256];
    uint16_t got = 0u, tot_len = 0u, off = 0u;
    uint8_t cfg_val = 1u;
    uint8_t cur_if = 0u, cur_cls = 0u, cur_sub = 0u, cur_proto = 0u;
    uint8_t hid_ifs[USB_MAX_HID_EPS];
    uint8_t hid_cnt = 0u;
    int i;

    memset(dev_desc, 0, sizeof(dev_desc));
    if (h->hal.set_ipg) h->hal.set_ipg(h->hal.ctx, 190u);
    if (usb_control(h, ls, 0u, 0x80u, 6u, 0x0100u, 0u, 8u, dev_desc, &got) != 0 || got < 8u) {
        h->dbg_step = 0x11u;
        h->dbg_info = (uint8_t)((port << 4) | (ls << 3) | (got & 7u));
        if (port <= USB_MAX_HUB_PORTS) {
            h->port_diag[port] = (uint16_t)(((uint16_t)h->dbg_step << 8) |
                                            ((ls & 1u) << 7) | (h->last_ctrl_fail & 0x7Fu));
        }
        snap_fail_dbg(h, port);
        return -1;
    }
    if (port <= USB_MAX_HUB_PORTS) {
        h->port_usb_hi[port] = h->hal.get_dbg ? (uint16_t)(h->hal.get_dbg(h->hal.ctx) >> 16) : 0u;
        h->port_trace[port]  = h->hal.get_trace ? h->hal.get_trace(h->hal.ctx) : 0u;
        h->port_diag2[port]  = h->hal.get_diag2 ? h->hal.get_diag2(h->hal.ctx) : 0u;
    }
    if (usb_control(h, ls, 0u, 0x00u, 5u, (uint16_t)new_addr, 0u, 0u, NULL, NULL) != 0) {
        h->dbg_step = 0x12u;
        h->dbg_info = (uint8_t)((port << 4) | (ls << 3));
        if (port <= USB_MAX_HUB_PORTS) {
            h->port_diag[port] = (uint16_t)(((uint16_t)h->dbg_step << 8) |
                                            ((ls & 1u) << 7) | (h->last_ctrl_fail & 0x7Fu));
        }
        snap_fail_dbg(h, port);
        return -1;
    }
    h->hal.delay_ms(h->hal.ctx, 10u);

    /* Non-fatal full device descriptor read after SET_ADDRESS */
    (void)usb_control(h, ls, new_addr, 0x80u, 6u, 0x0100u, 0u, 18u, dev_desc, &got);

    /* Read config header to get wTotalLength */
    memset(cfg, 0, sizeof(cfg));
    if (usb_control(h, ls, new_addr, 0x80u, 6u, 0x0200u, 0u, 9u, cfg, &got) != 0 || got < 9u) {
        h->dbg_step = 0x13u;
        h->dbg_info = (uint8_t)((port << 4) | (got & 0xFu));
        if (port <= USB_MAX_HUB_PORTS) {
            h->port_diag[port] = (uint16_t)(((uint16_t)h->dbg_step << 8) |
                                            ((ls & 1u) << 7) | (h->last_ctrl_fail & 0x7Fu));
        }
        snap_fail_dbg(h, port);
        return -1;
    }
    tot_len = (uint16_t)((uint16_t)cfg[2] | ((uint16_t)cfg[3] << 8));
    cfg_val = cfg[5];
    if (tot_len > sizeof(cfg)) tot_len = sizeof(cfg);
    if (usb_control(h, ls, new_addr, 0x80u, 6u, 0x0200u, 0u, tot_len, cfg, &got) != 0) {
        h->dbg_step = 0x14u;
        h->dbg_info = (uint8_t)tot_len;
        if (port <= USB_MAX_HUB_PORTS) {
            h->port_diag[port] = (uint16_t)(((uint16_t)h->dbg_step << 8) |
                                            ((ls & 1u) << 7) | (h->last_ctrl_fail & 0x7Fu));
        }
        snap_fail_dbg(h, port);
        return -1;
    }
    tot_len = got;

    if (usb_control(h, ls, new_addr, 0x00u, 9u, (uint16_t)cfg_val, 0u, 0u, NULL, NULL) != 0) {
        h->dbg_step = 0x15u;
        h->dbg_info = cfg_val;
        if (port <= USB_MAX_HUB_PORTS) {
            h->port_diag[port] = (uint16_t)(((uint16_t)h->dbg_step << 8) |
                                            ((ls & 1u) << 7) | (h->last_ctrl_fail & 0x7Fu));
        }
        snap_fail_dbg(h, port);
        return -1;
    }

    drop_port_eps(h, port);

    /* Walk configuration descriptor for composite Boot Keyboard / Mouse interfaces */
    while (off + 2u <= tot_len) {
        uint8_t dlen  = cfg[off];
        uint8_t dtype = cfg[off + 1u];
        if (dlen < 2u || off + dlen > tot_len) break;
        if (dtype == 4u && dlen >= 9u) { /* INTERFACE */
            cur_if    = cfg[off + 2u];
            cur_cls   = cfg[off + 5u];
            cur_sub   = cfg[off + 6u];
            cur_proto = cfg[off + 7u];
        } else if (dtype == 5u && dlen >= 7u) { /* ENDPOINT */
            uint8_t ep_addr = cfg[off + 2u];
            uint8_t ep_attr = cfg[off + 3u];
            uint8_t max_pkt = cfg[off + 4u];
            if ((ep_addr & 0x80u) && ((ep_attr & 3u) == 3u) && cur_cls == 3u && cur_sub == 1u) {
                usb_hid_kind_t kind = USB_HID_NONE;
                if (cur_proto == 1u) kind = USB_HID_KBD;
                else if (cur_proto == 2u) kind = USB_HID_MOUSE;
                if (kind != USB_HID_NONE) {
                    (void)add_hid_ep(h, port, new_addr, (uint8_t)(ep_addr & 0x0Fu),
                                     max_pkt, ls, kind);
                    if (hid_cnt < USB_MAX_HID_EPS) hid_ifs[hid_cnt++] = cur_if;
                }
            }
        }
        off = (uint16_t)(off + dlen);
    }

    /* Switch discovered HID interfaces to Boot Protocol and idle=0 */
    for (i = 0; i < (int)hid_cnt; i++) {
        (void)usb_control(h, ls, new_addr, 0x21u, 11u, 0u, hid_ifs[i], 0u, NULL, NULL); /* SET_PROTOCOL(0) */
        (void)usb_control(h, ls, new_addr, 0x21u, 10u, 0u, hid_ifs[i], 0u, NULL, NULL); /* SET_IDLE(0) */
    }
    if (hid_cnt > 0u) {
        h->dbg_step = 0x17u;
        h->dbg_info = (uint8_t)((port << 4) | (hid_cnt & 0xFu));
        if (port <= USB_MAX_HUB_PORTS) {
            h->port_diag[port] = (uint16_t)(0x1700u | ((ls & 1u) << 7) | (hid_cnt & 0x0Fu));
        }
        return 1;
    }
    {
        uint8_t step = (dev_desc[4] == 0x09u) ? 0x18u : 0x16u;
        h->dbg_step = step;
        h->dbg_info = (uint8_t)tot_len;
        if (port <= USB_MAX_HUB_PORTS) {
            h->port_diag[port] = (uint16_t)(((uint16_t)step << 8) | (uint8_t)tot_len);
        }
    }
    return 0;
}

static void poll_hub_ports(usb_host_t *h)
{
    uint8_t p;
    uint8_t pmask = 0u;
    if (!h->hub_ok) return;
    if (h->hal.set_ipg) h->hal.set_ipg(h->hal.ctx, 190u);

    for (p = 1u; p <= h->hub_ports && p <= USB_MAX_HUB_PORTS; p++) {
        uint8_t pstat[4];
        uint16_t got = 0u, st = 0u, ch = 0u;
        memset(pstat, 0, sizeof(pstat));
        if (usb_control(h, 0u, 1u, 0xA3u, 0u, 0u, p, 4u, pstat, &got) != 0 || got < 4u) {
            continue;
        }
        if (p == 1u) {
            h->hub_trace = h->hal.get_trace ? h->hal.get_trace(h->hal.ctx) : 0u;
            h->hub_diag2 = h->hal.get_diag2 ? h->hal.get_diag2(h->hal.ctx) : 0u;
        }
        st = (uint16_t)((uint16_t)pstat[0] | ((uint16_t)pstat[1] << 8));
        ch = (uint16_t)((uint16_t)pstat[2] | ((uint16_t)pstat[3] << 8));

        if (ch & 0x0001u) { /* C_PORT_CONNECTION */
            (void)usb_control(h, 0u, 1u, 0x23u, 1u, HUB_FEAT_C_PORT_CONN, p, 0u, NULL, NULL);
        }

        if (!(st & 0x0001u)) {
            if (h->port_conn[p]) {
                h->port_conn[p] = 0u;
                drop_port_eps(h, p);
            }
            h->port_diag[p] = 0u;
            h->port_pstat[p] = 0u;
            h->port_usb_hi[p] = 0u;
            h->port_trace[p] = 0u;
            h->port_diag2[p] = 0u;
            continue;
        }
        pmask |= (uint8_t)(1u << p);

        if (!h->port_conn[p] || !(st & 0x0002u)) {
            /* Reset newly attached downstream port */
            int k, rc;
            uint8_t ls = 0u;
            (void)usb_control(h, 0u, 1u, 0x23u, 3u, HUB_FEAT_PORT_RESET, p, 0u, NULL, NULL);
            h->hal.delay_ms(h->hal.ctx, 60u);
            for (k = 0; k < 5; k++) {
                if (usb_control(h, 0u, 1u, 0xA3u, 0u, 0u, p, 4u, pstat, &got) == 0 && got >= 4u) {
                    st = (uint16_t)((uint16_t)pstat[0] | ((uint16_t)pstat[1] << 8));
                    if (!(st & 0x0010u)) break;
                }
                h->hal.delay_ms(h->hal.ctx, 10u);
            }
            (void)usb_control(h, 0u, 1u, 0x23u, 1u, HUB_FEAT_C_PORT_RST, p, 0u, NULL, NULL);
            h->hal.delay_ms(h->hal.ctx, 20u);
            h->dbg_pstat = st;
            h->port_pstat[p] = st;
            ls = (uint8_t)((st & 0x0200u) != 0u);
            rc = enum_hid_device(h, p, (uint8_t)(2u + p), ls);
            if (h->hal.set_ipg) h->hal.set_ipg(h->hal.ctx, 190u);
            if (rc >= 0) {
                h->port_conn[p] = 1u;
            } else {
                h->port_conn[p] = 0u;
                (void)usb_control(h, 0u, 1u, 0x23u, 1u, HUB_FEAT_PORT_ENABLE, p, 0u, NULL, NULL);
            }
        }
    }
    h->dbg_ports = pmask;
}

static void handle_kbd_report(usb_host_t *h, usb_hid_ep_t *ep, const uint8_t *r, uint8_t rlen)
{
    uint8_t mods = r[0];
    int i, j;
    if (rlen < 3u) return;
    if (r[2] == 0x01u) return; /* ErrorRollOver */

    for (i = 2; i < 8 && i < (int)rlen; i++) {
        uint8_t u = r[i];
        int was_down = 0;
        if (u == 0x00u) continue;
        for (j = 0; j < 6; j++) {
            if (ep->prev_keys[j] == u) {
                was_down = 1;
                break;
            }
        }
        if (!was_down) {
            h->last_key_usage = u;
            if (h->key_cb) h->key_cb(h->cb_ctx, mods, u);
        }
    }
    for (j = 0; j < 6; j++) {
        ep->prev_keys[j] = ((2 + j) < (int)rlen) ? r[2 + j] : 0u;
    }
}

static void poll_hid_eps(usb_host_t *h)
{
    int i;
    uint8_t rx[64];
    if (h->hal.set_ipg) h->hal.set_ipg(h->hal.ctx, h->best_ipg);
    for (i = 0; i < USB_MAX_HID_EPS; i++) {
        usb_hid_ep_t *ep = &h->eps[i];
        uint8_t rlen = 0u;
        uint8_t dpid, res;
        if (!ep->active) continue;
        dpid = ep->toggle ? USB_PID_DATA1 : USB_PID_DATA0;
        set_speed_mode(h, ep->low_speed);
        res = h->hal.xfer(h->hal.ctx, ep->low_speed, USB_PID_IN, dpid,
                          ep->dev_addr, ep->ep_num, NULL, 0u, rx, &rlen);
        if (res == USB_RES_ACK) {
            ep->toggle ^= 1u;
            if (ep->kind == USB_HID_KBD && rlen <= 8u) {
                handle_kbd_report(h, ep, rx, rlen);
            } else if (ep->kind == USB_HID_MOUSE && rlen >= 3u && rlen <= 4u) {
                if (h->mouse_cb) {
                    h->mouse_cb(h->cb_ctx, (int8_t)rx[1], (int8_t)rx[2], rx[0]);
                }
            }
        }
    }
}

static void try_root_enum(usb_host_t *h)
{
    uint8_t dev0[18];
    uint16_t got = 0u;
    memset(dev0, 0, sizeof(dev0));
    h->dbg_step = 1u;
    h->dbg_info = 0u;
    if (usb_control(h, 0u, 0u, 0x80u, 6u, 0x0100u, 0u, 8u, dev0, &got) != 0) {
        h->dbg_step = 1u;
        h->dbg_info = (uint8_t)got;
        return; /* nothing yet at addr 0 */
    }
    if (got < 8u) {
        h->dbg_step = 2u;
        h->dbg_info = (uint8_t)got;
        return;
    }
    h->dbg_info = dev0[4];
    if (dev0[4] == 0x09u) {
        /* USB2514 Hub at address 0 -> assign addr 1 */
        uint8_t hdesc[9];
        uint8_t p;
        h->dbg_step = 4u;
        if (usb_control(h, 0u, 0u, 0x00u, 5u, 1u, 0u, 0u, NULL, NULL) != 0) return;
        h->hal.delay_ms(h->hal.ctx, 5u);
        h->dbg_step = 5u;
        if (usb_control(h, 0u, 1u, 0x00u, 9u, 1u, 0u, 0u, NULL, NULL) != 0) return;
        h->hub_ports = USB_MAX_HUB_PORTS;
        memset(hdesc, 0, sizeof(hdesc));
        if (usb_control(h, 0u, 1u, 0xA0u, 6u, 0x2900u, 0u, 9u, hdesc, &got) == 0 && got >= 3u) {
            if (hdesc[2] >= 1u && hdesc[2] <= USB_MAX_HUB_PORTS) {
                h->hub_ports = hdesc[2];
            }
        }
        for (p = 1u; p <= h->hub_ports; p++) {
            (void)usb_control(h, 0u, 1u, 0x23u, 3u, HUB_FEAT_PORT_POWER, p, 0u, NULL, NULL);
        }
        h->hal.delay_ms(h->hal.ctx, 100u);
        h->hub_ok = 1u;
        h->dbg_step = 6u;
        h->dbg_info = h->hub_ports;
        poll_hub_ports(h);
    } else {
        /* Direct HID device without hub */
        h->dbg_step = 3u;
        h->dbg_info = dev0[4];
        (void)enum_hid_device(h, 0u, 2u, 0u);
    }
}

static void usb_bus_reset(usb_host_t *h)
{
    /* Halt SOFs before 50 ms SE0 USB bus reset */
    h->hal.set_ctrl(h->hal.ctx, UCTRL_HUB_RST_N);
    h->hal.reg_wr(h->hal.ctx, ULPI_FUNC_CTRL, FUNC_BUS_RST);
    h->hal.delay_ms(h->hal.ctx, 50u);
    h->hal.reg_wr(h->hal.ctx, ULPI_FUNC_CTRL, FUNC_FS_HOST);
    h->cur_ls_mode = 0u;
    h->hal.set_ctrl(h->hal.ctx, UCTRL_HUB_RST_N | UCTRL_SOF_EN);
    h->hal.delay_ms(h->hal.ctx, 25u);
}

int usb_host_init(usb_host_t *h, const usb_hal_t *hal,
                  usb_key_cb_t key_cb, usb_mouse_cb_t mouse_cb, void *cb_ctx)
{
    int t;

    memset(h, 0, sizeof(*h));
    h->hal      = *hal;
    h->key_cb   = key_cb;
    h->mouse_cb = mouse_cb;
    h->cb_ctx   = cb_ctx;
    h->cur_ls_mode = 0xFFu;
    h->best_ipg = 190u;

    /* 1. Only pulse USB3300 PHY reset if ULPI 60 MHz PLL is not already locked */
    if (!(h->hal.get_status(h->hal.ctx) & UST_PLL_LOCKED)) {
        h->hal.set_ctrl(h->hal.ctx, UCTRL_PHY_RST);
        h->hal.delay_ms(h->hal.ctx, 10u);
        h->hal.set_ctrl(h->hal.ctx, 0u);
    } else {
        h->hal.set_ctrl(h->hal.ctx, 0u);
    }

    for (t = 0; t < 100; t++) {
        if (h->hal.get_status(h->hal.ctx) & UST_PLL_LOCKED) break;
        h->hal.delay_ms(h->hal.ctx, 1u);
    }
    if (!(h->hal.get_status(h->hal.ctx) & UST_PLL_LOCKED)) {
        return -1;
    }

    h->phy_vid = (uint16_t)((uint16_t)h->hal.reg_rd(h->hal.ctx, ULPI_VID_LO) |
                            ((uint16_t)h->hal.reg_rd(h->hal.ctx, ULPI_VID_HI) << 8));
    h->phy_pid = (uint16_t)((uint16_t)h->hal.reg_rd(h->hal.ctx, ULPI_PID_LO) |
                            ((uint16_t)h->hal.reg_rd(h->hal.ctx, ULPI_PID_HI) << 8));
    if (h->phy_vid == 0x0000u || h->phy_vid == 0xFFFFu) {
        return -1;
    }
    h->phy_ok = 1u;

    /* Enable host pull-downs on USB3300 */
    h->hal.reg_wr(h->hal.ctx, ULPI_OTG_CTRL, 0x06u);
    h->hal.reg_wr(h->hal.ctx, ULPI_FUNC_CTRL, FUNC_FS_HOST);
    h->cur_ls_mode = 0u;

    /* Release USB2514 hub reset (now clocked by exact 24.000 MHz PLL) */
    h->hal.set_ctrl(h->hal.ctx, UCTRL_HUB_RST_N);
    h->hal.delay_ms(h->hal.ctx, 100u);

    usb_bus_reset(h);

    try_root_enum(h);
    return 0;
}

void usb_host_poll(usb_host_t *h, uint32_t now_ms)
{
    if (!h->phy_ok) return;
    if ((now_ms - h->last_poll_ms) >= 8u) {
        h->last_poll_ms = now_ms;
        poll_hid_eps(h);
    }
    if (h->hub_ok) {
        uint32_t hub_iv = (h->kbd_count == 0u && h->mouse_count == 0u) ? 1000u : 250u;
        if ((now_ms - h->last_hub_ms) >= hub_iv) {
            h->last_hub_ms = now_ms;
            poll_hub_ports(h);
        }
    } else if (h->kbd_count == 0u && h->mouse_count == 0u &&
               (now_ms - h->last_hub_ms) >= 4000u) {
        h->last_hub_ms = now_ms;
        usb_bus_reset(h);
        try_root_enum(h);
    }
}
