/* SPDX-License-Identifier: MIT */
/* Pano5250 — NXP ISP1760BE/ISP1761 + SMSC USB2513 Host Driver for Pano Logic G1 */
/* Adapted from David Kuder's G1 ISP1760BE driver and relicensed under MIT. */

#include "isp1760_host.h"
#include "pano5250_hw.h"

#define ISP_REG(off)   (*(volatile uint32_t *)(uintptr_t)(ISP_USB_BASE + (uint32_t)(off)))
#define ISP_REG16(off) (*(volatile uint16_t *)(uintptr_t)(ISP_USB_BASE + (uint32_t)(off)))

#define ISP_USBCMD         0x0020u
#define ISP_CONFIGFLAG     0x0060u
#define ISP_PORTSC1        0x0064u
#define ISP_ISO_SKIP       0x0134u
#define ISP_INT_DONE       0x0140u
#define ISP_INT_SKIP       0x0144u
#define ISP_INT_LAST       0x0148u
#define ISP_ATL_DONE       0x0150u
#define ISP_ATL_SKIP       0x0154u
#define ISP_ATL_LAST       0x0158u
#define ISP_HW_MODE_CTRL   0x0300u
#define ISP_CHIP_ID        0x0304u
#define ISP_SCRATCH        0x0308u
#define ISP_SW_RESET       0x030Cu
#define ISP_BUFFER_STATUS  0x0334u
#define ISP_MEMORY_REG     0x033Cu
#define ISP_PORT1_CTRL     0x0374u

#define ISP_INT_PTD0_OFF   0x0800u
#define ISP_ATL_PTD0_OFF   0x0C00u
#define ISP_ATL_PAY_OFF    0x1000u
#define ISP_INT_PAY_OFF    0x2000u

#define TOK_OUT            0u
#define TOK_IN             1u
#define TOK_SETUP          2u

#define EPT_CTRL           0u
#define EPT_INT            3u

#ifndef ISP_CFG_BUF_BYTES
#define ISP_CFG_BUF_BYTES 512
#endif
#ifdef G1_LPDDR_BOOT
__attribute__((section(".lpddr_bss")))
#endif
static uint8_t g_cfg_buf[ISP_CFG_BUF_BYTES];

#ifdef ISP_USB_NO_LOG
#define log_str(s)   ((void)0)
#define log_hex32(v) ((void)0)
#else
static isp_usb_log_fn_t g_log = 0;
static uint8_t g_int_err_log = 0u;
static uint8_t g_int_ok_log = 0u;

static void log_str(const char *s)
{
    if (g_log) g_log(s);
}

static void log_hex32(uint32_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    char buf[9];
    int i;
    for (i = 0; i < 8; i++) {
        buf[i] = hex[(v >> ((7 - i) * 4)) & 0xFu];
    }
    buf[8] = '\0';
    log_str(buf);
}
#endif

static void mem_zero(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static void delay_us(uint32_t us)
{
    uint32_t cyc = us * 25u;
    uint32_t t0 = TIMER_CYCLES_LO;
    while ((uint32_t)(TIMER_CYCLES_LO - t0) < cyc) {
    }
}

static void delay_ms(uint32_t ms)
{
    while (ms--) {
        delay_us(1000u);
    }
}

static void usb2513_reset_hw_default(uint32_t gpio_keep)
{
    /* Hold SCL/CFG_SEL0 (H2) and SDA (H3) low across RESET_N rising edge */
    UHUB_I2C_OUT = 0u;
    TIMER_GPIO_OUT = gpio_keep;
    delay_ms(15u);
    TIMER_GPIO_OUT = gpio_keep | GPIO_UHUB_RST_N;
    delay_ms(10u);
    UHUB_I2C_OUT = UHUB_I2C_SCL_OE_N | UHUB_I2C_SDA_OE_N;
    delay_ms(10u);
}

static void isp_mem_write(uint16_t off, const void *src, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)src;
    uint32_t i, b;
    for (i = 0u; i < len; i += 4u) {
        uint32_t w = 0u;
        for (b = 0u; b < 4u && (i + b) < len; b++) {
            w |= ((uint32_t)p[i + b]) << (b * 8u);
        }
        ISP_REG(off + i) = w;
    }
}

static void isp_mem_read(uint16_t off, void *dst, uint32_t len)
{
    uint8_t *p = (uint8_t *)dst;
    uint16_t base = (uint16_t)(off & ~7u);
    uint32_t end  = (uint32_t)off + len;
    uint32_t cur, b;
    ISP_REG(ISP_MEMORY_REG) = (uint32_t)base;
    delay_us(2u);
    for (cur = base; cur < end; cur += 4u) {
        uint32_t w = ISP_REG(cur);
        for (b = 0u; b < 4u; b++) {
            uint32_t pos = cur + b;
            if (pos >= off && pos < end) {
                p[pos - off] = (uint8_t)(w >> (b * 8u));
            }
        }
    }
}

static void build_ptd(uint32_t ptd[8], const isp_usb_dev_t *dev,
                      uint8_t ep, uint8_t token, uint8_t ep_type,
                      uint16_t mps, uint16_t len, uint8_t dt,
                      uint16_t pay_off, uint8_t uframe, uint8_t rl)
{
    uint32_t split = (dev->speed != ISP_USB_SPEED_HIGH) ? 1u : 0u;
    uint32_t se    = (dev->speed == ISP_USB_SPEED_LOW) ? 2u : 0u;
    uint16_t dsa   = (uint16_t)((pay_off - 0x0400u) >> 3);

    ptd[0] = 1u |
             (((uint32_t)len & 0x7FFFu) << 3) |
             (((uint32_t)mps & 0x7FFu) << 18) |
             (1u << 29) |
             (((uint32_t)ep & 1u) << 31);

    ptd[1] = (((uint32_t)ep >> 1) & 7u) |
             (((uint32_t)dev->addr & 0x7Fu) << 3) |
             (((uint32_t)token & 3u) << 10) |
             (((uint32_t)ep_type & 3u) << 12);
    if (split) {
        ptd[1] |= (1u << 14) |
                  ((se & 3u) << 16) |
                  (((uint32_t)dev->tt_port & 0x7Fu) << 18) |
                  (((uint32_t)dev->tt_hub & 0x7Fu) << 25);
    }

    ptd[2] = ((uint32_t)uframe & 0xFFu) |
             (((uint32_t)dsa & 0xFFFFu) << 8) |
             (((uint32_t)rl & 0xFu) << 25);

    ptd[3] = (1u << 31) |
             (((uint32_t)dt & 1u) << 25) |
             (3u << 23) |
             (((uint32_t)rl & 0xFu) << 19);

    ptd[4] = (ep_type == EPT_INT) ? 0x01u : 0u;
    ptd[5] = (split && ep_type == EPT_INT) ? 0xFFu : 0u;
    ptd[6] = 0u;
    ptd[7] = 0u;
}

static int isp_run_atl(isp_usb_bus_t *bus, const isp_usb_dev_t *dev,
                       uint8_t ep, uint8_t token, uint8_t ep_type,
                       uint16_t mps, uint8_t *dt_io, void *data, uint16_t len)
{
    uint8_t rl = (dev->speed == ISP_USB_SPEED_HIGH) ? 15u : 0u;
    uint8_t dt = dt_io ? *dt_io : 0u;
    uint16_t done = 0u;
    uint16_t rem = len;
    uint8_t *buf = (uint8_t *)data;
    uint32_t t_start = TIMER_CYCLES_LO;

    for (;;) {
        uint32_t ptd[8];
        uint32_t ptd_rb[4] = {0u, 0u, 0u, 0u};
        uint32_t t0, polls = 0u;
        int timed_out = 0;

        build_ptd(ptd, dev, ep, token, ep_type, mps, rem, dt,
                  ISP_ATL_PAY_OFF, 0u, rl);
        if (rem > 0u && token != TOK_IN) {
            isp_mem_write(ISP_ATL_PAY_OFF, buf + done, rem);
        }

        (void)ISP_REG16(ISP_ATL_DONE);
        isp_mem_write(ISP_ATL_PTD0_OFF + 4u, &ptd[1], 28u);
        ISP_REG(ISP_ATL_PTD0_OFF) = ptd[0];
        ISP_REG(ISP_ATL_SKIP) = 0xFFFFFFFEu;
        ISP_REG(ISP_BUFFER_STATUS) |= 0x01u;

        t0 = TIMER_CYCLES_LO;
        while ((ISP_REG16(ISP_ATL_DONE) & 1u) == 0u) {
            delay_us(50u);
            if ((++polls & 3u) == 0u) {
                isp_mem_read(ISP_ATL_PTD0_OFF, ptd_rb, 16u);
                if ((ptd_rb[0] & 1u) == 0u || (ptd_rb[3] & 0x80000000u) == 0u) {
                    break;
                }
            }
            if ((uint32_t)(TIMER_CYCLES_LO - t0) > (25u * 500000u)) {
                timed_out = 1;
                break;
            }
        }

        isp_mem_read(ISP_ATL_PTD0_OFF, ptd_rb, 16u);
        (void)ISP_REG16(ISP_ATL_DONE);
        bus->last_dw3 = ptd_rb[3];
        ISP_REG(ISP_ATL_SKIP) = 0xFFFFFFFFu;
        ISP_REG(ISP_ATL_PTD0_OFF) = 0u;
        ISP_REG(ISP_BUFFER_STATUS) &= ~0x01u;
        delay_us(50u);

        dt = (uint8_t)((ptd_rb[3] >> 25) & 1u);
        if (timed_out) {
            if (dt_io) *dt_io = dt;
            return -1;
        }
        if (ptd_rb[3] & (1u << 30)) {
            if (dt_io) *dt_io = dt;
            return -2;
        }
        if (ptd_rb[3] & ((1u << 29) | (1u << 28))) {
            if (dt_io) *dt_io = dt;
            return -3;
        }

        {
            uint16_t xferred = (uint16_t)(ptd_rb[3] & 0x7FFFu);
            if (xferred > rem) xferred = rem;
            if (xferred > 0u && token == TOK_IN) {
                isp_mem_read(ISP_ATL_PAY_OFF, buf + done, xferred);
            }
            done = (uint16_t)(done + xferred);
            rem  = (uint16_t)(rem - xferred);
        }

        if ((ptd_rb[3] & (1u << 31)) == 0u || (len > 0u && rem == 0u)) {
            break;
        }
        if ((uint32_t)(TIMER_CYCLES_LO - t_start) > (25u * 2000000u)) {
            if (dt_io) *dt_io = dt;
            return -1;
        }
        delay_us(200u);
    }

    if (dt_io) *dt_io = dt;
    return (int)done;
}

static int ctrl_xfer_once(isp_usb_bus_t *bus, const isp_usb_dev_t *dev,
                          uint8_t bmRequestType, uint8_t bRequest,
                          uint16_t wValue, uint16_t wIndex,
                          void *data, uint16_t wLength)
{
    uint8_t setup[8];
    uint8_t dt = 0u, st_dt = 1u;
    uint16_t max_chunk, rem;
    uint8_t *p;
    uint8_t dir_in;
    int rc;

    setup[0] = bmRequestType;
    setup[1] = bRequest;
    setup[2] = (uint8_t)(wValue & 0xFFu);
    setup[3] = (uint8_t)(wValue >> 8);
    setup[4] = (uint8_t)(wIndex & 0xFFu);
    setup[5] = (uint8_t)(wIndex >> 8);
    setup[6] = (uint8_t)(wLength & 0xFFu);
    setup[7] = (uint8_t)(wLength >> 8);

    rc = isp_run_atl(bus, dev, 0u, TOK_SETUP, EPT_CTRL, dev->ep0_mps, &dt, setup, 8u);
    if (rc < 0) return rc;

    max_chunk = (dev->speed != ISP_USB_SPEED_HIGH && dev->ep0_mps > 0u)
                ? (uint16_t)dev->ep0_mps : 512u;
    rem = wLength;
    p = (uint8_t *)data;
    dir_in = (bmRequestType & 0x80u) ? 1u : 0u;
    dt = 1u;
    while (rem > 0u) {
        uint16_t chunk = (rem > max_chunk) ? max_chunk : rem;
        rc = isp_run_atl(bus, dev, 0u, dir_in ? TOK_IN : TOK_OUT, EPT_CTRL,
                         dev->ep0_mps, &dt, p, chunk);
        if (rc < 0) return rc;
        p += rc;
        rem = (uint16_t)(rem - (uint16_t)rc);
        if ((uint16_t)rc < chunk) break;
    }

    rc = isp_run_atl(bus, dev, 0u, dir_in ? TOK_OUT : TOK_IN, EPT_CTRL,
                     dev->ep0_mps, &st_dt, 0, 0u);
    if (rc < 0) return rc;
    return (int)(p - (uint8_t *)data);
}

int isp_usb_ctrl_xfer(isp_usb_bus_t *bus, const isp_usb_dev_t *dev,
                      uint8_t bmRequestType, uint8_t bRequest,
                      uint16_t wValue, uint16_t wIndex,
                      void *data, uint16_t wLength)
{
    int rc = -1;
    int attempt;
    for (attempt = 0; attempt < 3; attempt++) {
        rc = ctrl_xfer_once(bus, dev, bmRequestType, bRequest, wValue, wIndex, data, wLength);
        if (rc >= 0 || rc == -2) return rc;
        delay_ms(5u);
    }
    return rc;
}

static uint8_t calc_int_uframe(const isp_usb_dev_t *dev, uint8_t interval)
{
    if (dev->speed == ISP_USB_SPEED_HIGH) return 0x08u;
    if (interval >= 16u) return 0x40u;
    if (interval >= 8u)  return 0x20u;
    return 0x08u;
}

static uint32_t highest_bit_mask(uint32_t mask)
{
    uint32_t last = 1u;
    uint32_t i;
    for (i = 0u; i < 32u; i++) {
        if (mask & (1u << i)) last = (1u << i);
    }
    return last;
}

void isp_usb_int_in_clear_slots(isp_usb_bus_t *bus)
{
    uint8_t s;
    bus->int_active_mask = 0u;
    bus->int_done_latch  = 0u;
#ifndef ISP_USB_NO_LOG
    g_int_err_log = 0u;
    g_int_ok_log  = 0u;
#endif
    ISP_REG(ISP_INT_SKIP) = 0xFFFFFFFFu;
    (void)ISP_REG(ISP_INT_DONE);
    for (s = 0u; s < ISP_USB_MAX_INT_SLOTS; s++) {
        ISP_REG(ISP_INT_PTD0_OFF + (uint16_t)s * 32u) = 0u;
    }
    ISP_REG(ISP_BUFFER_STATUS) &= ~0x02u;
}

int isp_usb_int_in_arm_slot(isp_usb_bus_t *bus, isp_usb_dev_t *dev,
                            uint8_t ep_idx, uint8_t slot)
{
    const isp_usb_hid_ep_t *ep;
    uint16_t mps, ptd_off, pay_off;
    uint32_t ptd[8];

    if (!bus || !dev || slot >= ISP_USB_MAX_INT_SLOTS || ep_idx >= dev->hid_ep_count) {
        return -1;
    }
    ep = &dev->hid_eps[ep_idx];
    mps = ep->mps_in ? ep->mps_in : 8u;
    if (mps > 64u) mps = 64u;
    ptd_off = (uint16_t)(ISP_INT_PTD0_OFF + (uint16_t)slot * 32u);
    pay_off = (uint16_t)(ISP_INT_PAY_OFF + (uint16_t)slot * 64u);

    build_ptd(ptd, dev, ep->ep_in & 0x0Fu, TOK_IN, EPT_INT,
              mps, mps, ep->dt_in, pay_off, calc_int_uframe(dev, ep->interval), 0u);
    isp_mem_write((uint16_t)(ptd_off + 4u), &ptd[1], 28u);
    ISP_REG(ptd_off) = ptd[0];

    bus->int_active_mask |= (1u << slot);
    ISP_REG(ISP_INT_LAST) = highest_bit_mask(bus->int_active_mask);
    ISP_REG(ISP_INT_SKIP) = ~bus->int_active_mask;
    ISP_REG(ISP_BUFFER_STATUS) |= 0x02u;
    return 0;
}

int isp_usb_int_in_poll_slot(isp_usb_bus_t *bus, isp_usb_dev_t *dev,
                             uint8_t ep_idx, uint8_t slot,
                             void *buf, uint16_t max_len)
{
    uint32_t mask, dw3;
    uint16_t ptd_off, pay_off;
    uint32_t ptd_rb[4] = {0u, 0u, 0u, 0u};
    int done, out_len = 0;

    if (!bus || !dev || slot >= ISP_USB_MAX_INT_SLOTS || ep_idx >= dev->hid_ep_count) {
        return -1;
    }
    mask    = (1u << slot);
    ptd_off = (uint16_t)(ISP_INT_PTD0_OFF + (uint16_t)slot * 32u);
    pay_off = (uint16_t)(ISP_INT_PAY_OFF + (uint16_t)slot * 64u);

    bus->int_done_latch |= ISP_REG(ISP_INT_DONE);
    done = ((bus->int_done_latch & mask) != 0u);
    if (!done && ((bus->poll_cnt & 3u) == 0u)) {
        isp_mem_read(ptd_off, ptd_rb, 16u);
        if ((ptd_rb[0] & 1u) == 0u || (ptd_rb[3] & 0x80000000u) == 0u) {
            done = 1;
        }
    }
    if (!done) return 0;

    bus->int_done_latch &= ~mask;
    isp_mem_read(ptd_off, ptd_rb, 16u);
    dw3 = ptd_rb[3];
    bus->last_dw3 = dw3;

    bus->int_active_mask &= ~mask;
    ISP_REG(ISP_INT_SKIP) = ~bus->int_active_mask;
    ISP_REG(ptd_off) = 0u;

    dev->hid_eps[ep_idx].dt_in = (uint8_t)((dw3 >> 25) & 1u);

    if (dw3 & (1u << 30)) {
        out_len = -2;
    } else if (dw3 & ((1u << 29) | (1u << 28))) {
        out_len = -3;
    } else {
        uint16_t n = (uint16_t)(dw3 & 0x03FFu);
        if (n > max_len) n = max_len;
        if (n > 0u && buf) {
            isp_mem_read(pay_off, buf, n);
        }
        out_len = (int)n;
    }
#ifndef ISP_USB_NO_LOG
    if (out_len < 0) {
        if (g_int_err_log < 4u) {
            g_int_err_log++;
            log_str("INT ERR s=");
            log_hex32((uint32_t)slot);
            log_str(" d3=");
            log_hex32(dw3);
            log_str("\r\n");
        }
    } else if (out_len >= 0 && g_int_ok_log < 4u) {
        g_int_ok_log++;
        log_str("INT OK s=");
        log_hex32((uint32_t)slot);
        log_str(" n=");
        log_hex32((uint32_t)out_len);
        log_str(" d3=");
        log_hex32(dw3);
        if (out_len >= 4 && buf) {
            const uint8_t *bp = (const uint8_t *)buf;
            uint32_t w = ((uint32_t)bp[0] << 24) | ((uint32_t)bp[1] << 16) |
                         ((uint32_t)bp[2] << 8)  | (uint32_t)bp[3];
            log_str(" b=");
            log_hex32(w);
        }
        log_str("\r\n");
    }
#endif
    (void)isp_usb_int_in_arm_slot(bus, dev, ep_idx, slot);
    return out_len;
}

static int alloc_dev_slot(const isp_usb_bus_t *bus)
{
    uint8_t i;
    for (i = 0u; i < ISP_USB_MAX_DEVS; i++) {
        if (bus->devs[i].addr == 0u) return (int)i;
    }
    return -1;
}

static int port_has_child(const isp_usb_bus_t *bus, uint8_t hub_addr, uint8_t port)
{
    uint8_t i;
    for (i = 0u; i < ISP_USB_MAX_DEVS; i++) {
        if (bus->devs[i].addr != 0u &&
            bus->devs[i].parent_addr == hub_addr &&
            bus->devs[i].parent_port == port) {
            return 1;
        }
    }
    return 0;
}

static void remove_dev_idx(isp_usb_bus_t *bus, uint8_t idx)
{
    uint8_t addr = bus->devs[idx].addr;
    uint8_t is_hub = bus->devs[idx].is_hub;
    uint8_t i;
    mem_zero(&bus->devs[idx], (uint32_t)sizeof(bus->devs[idx]));
    if (is_hub && addr != 0u) {
        for (i = 0u; i < ISP_USB_MAX_DEVS; i++) {
            if (bus->devs[i].addr != 0u && bus->devs[i].parent_addr == addr) {
                remove_dev_idx(bus, i);
            }
        }
    }
}

static void remove_port_subtree(isp_usb_bus_t *bus, uint8_t parent_addr, uint8_t parent_port)
{
    uint8_t i;
    for (i = 0u; i < ISP_USB_MAX_DEVS; i++) {
        if (bus->devs[i].addr != 0u &&
            bus->devs[i].parent_addr == parent_addr &&
            bus->devs[i].parent_port == parent_port) {
            remove_dev_idx(bus, i);
        }
    }
}

static int enum_usb_dev(isp_usb_bus_t *bus, uint8_t speed,
                        uint8_t parent_addr, uint8_t parent_port,
                        uint8_t tt_hub, uint8_t tt_port, uint8_t depth);

static int reset_and_enum_port(isp_usb_bus_t *bus, const isp_usb_dev_t *hub,
                               uint8_t p, uint8_t depth)
{
    uint8_t pst[4] = {0u, 0u, 0u, 0u};
    uint16_t ps = 0u;
    int t;
    uint8_t cspd, c_hub, c_port;

    (void)isp_usb_ctrl_xfer(bus, hub, 0x23u, 0x01u, 16u, p, 0, 0u);
    (void)isp_usb_ctrl_xfer(bus, hub, 0x23u, 0x01u, 17u, p, 0, 0u);
    (void)isp_usb_ctrl_xfer(bus, hub, 0x23u, 0x03u, 4u, p, 0, 0u);
    delay_ms(40u);
    for (t = 0; t < 15; t++) {
        if (isp_usb_ctrl_xfer(bus, hub, 0xA3u, 0x00u, 0u, p, pst, 4u) >= 4) {
            ps = (uint16_t)pst[0] | ((uint16_t)pst[1] << 8);
            if ((ps & (1u << 4)) == 0u && (ps & (1u << 1)) != 0u) break;
        }
        delay_ms(10u);
    }
    (void)isp_usb_ctrl_xfer(bus, hub, 0x23u, 0x01u, 20u, p, 0, 0u);
    delay_ms(20u);
    if ((ps & 2u) == 0u) return 0;

    cspd = ISP_USB_SPEED_FULL;
    if (ps & (1u << 9))       cspd = ISP_USB_SPEED_LOW;
    else if (ps & (1u << 10)) cspd = ISP_USB_SPEED_HIGH;

    c_hub  = (hub->speed == ISP_USB_SPEED_HIGH && cspd != ISP_USB_SPEED_HIGH) ? hub->addr : hub->tt_hub;
    c_port = (hub->speed == ISP_USB_SPEED_HIGH && cspd != ISP_USB_SPEED_HIGH) ? p : hub->tt_port;
    return enum_usb_dev(bus, cspd, hub->addr, p, c_hub, c_port, depth);
}

static int enum_usb_dev(isp_usb_bus_t *bus, uint8_t speed,
                        uint8_t parent_addr, uint8_t parent_port,
                        uint8_t tt_hub, uint8_t tt_port, uint8_t depth)
{
    uint8_t idx, new_addr, cfg_val, cur_cls = 0u, cur_sub = 0u, cur_prt = 0u, cur_if = 0u;
    uint16_t cur_rdesc_len = 0u, tot;
    uint32_t pos = 0u;
    isp_usb_dev_t *dev;
    uint8_t ddesc[18];
    int slot_idx, rc;

    if (depth > 3u) return 0;
    slot_idx = alloc_dev_slot(bus);
    if (slot_idx < 0) return 0;

    idx = (uint8_t)slot_idx;
    dev = &bus->devs[idx];
    mem_zero(dev, (uint32_t)sizeof(*dev));
    dev->speed       = speed;
    dev->parent_addr = parent_addr;
    dev->parent_port = parent_port;
    dev->tt_hub      = tt_hub;
    dev->tt_port     = tt_port;
    dev->ep0_mps     = (speed == ISP_USB_SPEED_HIGH) ? 64u : 8u;

    mem_zero(ddesc, (uint32_t)sizeof(ddesc));
    rc = isp_usb_ctrl_xfer(bus, dev, 0x80u, 0x06u, 0x0100u, 0u, ddesc, 8u);
    if (rc < 8) {
        log_str("USB E=");
        log_hex32((uint32_t)rc);
        log_str("\r\n");
        return -1;
    }
    if (ddesc[7] >= 8u && ddesc[7] <= 64u) dev->ep0_mps = ddesc[7];

    new_addr = (uint8_t)(idx + 1u);
    rc = isp_usb_ctrl_xfer(bus, dev, 0x00u, 0x05u, new_addr, 0u, 0, 0u);
    if (rc < 0) {
        return -1;
    }
    delay_ms(4u);
    dev->addr = new_addr;
    if ((uint8_t)(idx + 1u) > bus->dev_count) {
        bus->dev_count = (uint8_t)(idx + 1u);
    }

    if (isp_usb_ctrl_xfer(bus, dev, 0x80u, 0x06u, 0x0100u, 0u, ddesc, 18u) >= 18) {
        dev->vid = (uint16_t)ddesc[8] | ((uint16_t)ddesc[9] << 8);
        dev->pid = (uint16_t)ddesc[10] | ((uint16_t)ddesc[11] << 8);
        if (ddesc[4] == 0x09u) dev->is_hub = 1u;
    }

    mem_zero(g_cfg_buf, (uint32_t)sizeof(g_cfg_buf));
    tot = 9u;
    rc = isp_usb_ctrl_xfer(bus, dev, 0x80u, 0x06u, 0x0200u, 0u, g_cfg_buf, 9u);
    if (rc < 9) {
        return 0;
    }
    tot = (uint16_t)g_cfg_buf[2] | ((uint16_t)g_cfg_buf[3] << 8);
    if (tot > (uint16_t)sizeof(g_cfg_buf)) tot = (uint16_t)sizeof(g_cfg_buf);
    rc = isp_usb_ctrl_xfer(bus, dev, 0x80u, 0x06u, 0x0200u, 0u, g_cfg_buf, tot);
    if (rc < (int)tot) {
        return 0;
    }

    cfg_val = g_cfg_buf[5];
    while ((pos + 2u) <= tot) {
        uint8_t dlen  = g_cfg_buf[pos];
        uint8_t dtype = g_cfg_buf[pos + 1u];
        if (dlen < 2u || (pos + dlen) > tot) break;
        if (dtype == 4u && dlen >= 9u) {
            cur_if        = g_cfg_buf[pos + 2u];
            cur_cls       = g_cfg_buf[pos + 5u];
            cur_sub       = g_cfg_buf[pos + 6u];
            cur_prt       = g_cfg_buf[pos + 7u];
            cur_rdesc_len = 0u;
            if (cur_cls == 0x09u) dev->is_hub = 1u;
        } else if (dtype == 0x21u && dlen >= 9u && cur_cls == 0x03u) {
            if (g_cfg_buf[pos + 6u] == 0x22u) {
                cur_rdesc_len = (uint16_t)g_cfg_buf[pos + 7u] | ((uint16_t)g_cfg_buf[pos + 8u] << 8);
            }
        } else if (dtype == 5u && dlen >= 7u) {
            uint8_t ep_addr = g_cfg_buf[pos + 2u];
            uint8_t bm_attr = g_cfg_buf[pos + 3u] & 3u;
            uint16_t mps    = (uint16_t)g_cfg_buf[pos + 4u] | ((uint16_t)(g_cfg_buf[pos + 5u] & 7u) << 8);
            uint8_t ivl     = g_cfg_buf[pos + 6u];
            if (cur_cls == 0x03u && bm_attr == 3u && (ep_addr & 0x80u)) {
                dev->has_hid = 1u;
                if (dev->hid_ep_count < ISP_USB_MAX_HID_EPS) {
                    isp_usb_hid_ep_t *hep = &dev->hid_eps[dev->hid_ep_count++];
                    hep->iface     = cur_if;
                    hep->subclass  = cur_sub;
                    hep->proto     = cur_prt;
                    hep->ep_in     = ep_addr;
                    hep->interval  = ivl;
                    hep->dt_in     = 0u;
                    hep->mps_in    = mps ? mps : 8u;
                    hep->rdesc_len = cur_rdesc_len;
                }
            }
        }
        pos += dlen;
    }

    (void)isp_usb_ctrl_xfer(bus, dev, 0x00u, 0x09u, cfg_val, 0u, 0, 0u);
    delay_ms(4u);

    log_str("DEV ");
    log_hex32(((uint32_t)dev->vid << 16) | dev->pid);
    if (dev->is_hub)  log_str(" HUB");
    if (dev->has_hid) log_str(" HID");
    log_str("\r\n");

    if (dev->is_hub) {
        uint8_t hdesc[16];
        uint8_t nports, p;
        uint32_t pgood_ms;
        mem_zero(hdesc, (uint32_t)sizeof(hdesc));
        if (isp_usb_ctrl_xfer(bus, dev, 0xA0u, 0x06u, 0x2900u, 0u, hdesc, 9u) < 7) {
            return 0;
        }
        nports = hdesc[2];
        if (nports > 7u) nports = 7u;
        dev->hub_ports = nports;
        pgood_ms = (uint32_t)hdesc[5] * 2u + 400u;
        if (pgood_ms < 500u) pgood_ms = 500u;

        for (p = 1u; p <= nports; p++) {
            (void)isp_usb_ctrl_xfer(bus, dev, 0x23u, 0x03u, 8u, p, 0, 0u);
        }
        delay_ms(pgood_ms);

        for (p = 1u; p <= nports; p++) {
            uint8_t pst[4] = {0u, 0u, 0u, 0u};
            uint16_t ps;

            if (isp_usb_ctrl_xfer(bus, dev, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4) continue;
            ps = (uint16_t)pst[0] | ((uint16_t)pst[1] << 8);
            if ((ps & 1u) == 0u) continue;
            (void)reset_and_enum_port(bus, dev, p, (uint8_t)(depth + 1u));
        }
    }
    return 0;
}

int isp_usb_poll_hotplug(isp_usb_bus_t *bus)
{
    uint8_t step;

    if (!bus) return 0;

    if (!bus->root_connected || bus->dev_count == 0u) {
        if (ISP_REG(ISP_PORTSC1) & 1u) {
            (void)isp_usb_scan_bus(bus);
            return (bus->dev_count > 0u) ? 1 : 0;
        }
        return 0;
    }

    for (step = 0u; step < ISP_USB_MAX_DEVS; step++) {
        uint8_t i = bus->hp_dev_idx;
        isp_usb_dev_t *dev;
        uint8_t p;
        uint8_t pst[4] = {0u, 0u, 0u, 0u};
        uint16_t ps, pc;
        int conn, en, had;

        if (i >= ISP_USB_MAX_DEVS) i = 0u;
        dev = &bus->devs[i];
        if (dev->addr == 0u || !dev->is_hub || dev->hub_ports == 0u) {
            bus->hp_dev_idx = (uint8_t)((i + 1u) % ISP_USB_MAX_DEVS);
            bus->hp_port = 1u;
            continue;
        }
        p = bus->hp_port;
        if (p < 1u || p > dev->hub_ports) p = 1u;

        if (p >= dev->hub_ports) {
            bus->hp_dev_idx = (uint8_t)((i + 1u) % ISP_USB_MAX_DEVS);
            bus->hp_port = 1u;
        } else {
            bus->hp_dev_idx = i;
            bus->hp_port = (uint8_t)(p + 1u);
        }

        if (isp_usb_ctrl_xfer(bus, dev, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4) break;
        ps   = (uint16_t)pst[0] | ((uint16_t)pst[1] << 8);
        pc   = (uint16_t)pst[2] | ((uint16_t)pst[3] << 8);
        conn = (ps & 1u) != 0u;
        en   = (ps & 2u) != 0u;
        had  = port_has_child(bus, dev->addr, p);
        if ((pc & 3u) == 0u && conn == had && (!conn || en)) break;

        log_str("USB HP ");
        log_hex32(((uint32_t)dev->addr << 24) | ((uint32_t)p << 16) | (uint32_t)ps);
        log_str("\r\n");
        (void)isp_usb_ctrl_xfer(bus, dev, 0x23u, 0x01u, 16u, p, 0, 0u);
        (void)isp_usb_ctrl_xfer(bus, dev, 0x23u, 0x01u, 17u, p, 0, 0u);
        if (had) remove_port_subtree(bus, dev->addr, p);
        if (conn) {
            delay_ms(10u);
            (void)reset_and_enum_port(bus, dev, p, 1u);
        }
        return 1;
    }

    return 0;
}

int isp_usb_scan_bus(isp_usb_bus_t *bus)
{
    uint32_t psc;
    int t;
    isp_usb_int_in_clear_slots(bus);
    bus->dev_count = 0u;
    mem_zero(bus->devs, (uint32_t)sizeof(bus->devs));

    psc = ISP_REG(ISP_PORTSC1);
    bus->portsc1        = psc;
    bus->root_connected = (uint8_t)(psc & 1u);
    bus->root_enabled   = 0u;
    if (!bus->root_connected) {
        log_str("USB 0\r\n");
        return 0;
    }

    ISP_REG(ISP_PORTSC1) = (psc & ~(1u << 2)) | (1u << 8);
    delay_ms(50u);
    ISP_REG(ISP_PORTSC1) &= ~(1u << 8);
    delay_ms(10u);

    for (t = 0; t < 20; t++) {
        psc = ISP_REG(ISP_PORTSC1);
        if (psc & (1u << 2)) break;
        delay_ms(5u);
    }
    bus->portsc1      = psc;
    bus->root_enabled = (uint8_t)((psc >> 2) & 1u);
    if (!bus->root_enabled) return -1;
    delay_ms(20u);

    return enum_usb_dev(bus, ISP_USB_SPEED_HIGH, 0u, 1u, 0u, 0u, 0u);
}

int isp_usb_host_init(isp_usb_bus_t *bus, isp_usb_log_fn_t log_fn)
{
    uint32_t gpio_keep;
    uint16_t id16;
    int t;

#ifdef ISP_USB_NO_LOG
    (void)log_fn;
#else
    g_log = log_fn;
#endif
    mem_zero(bus, (uint32_t)sizeof(*bus));

    bus->dcm_locked = (uint8_t)((USB_BRIDGE_STAT & USB_BRIDGE_DCM_LOCKED) != 0u);
    if (!bus->dcm_locked) {
        log_str("USB DCM\r\n");
        return -1;
    }

    gpio_keep = TIMER_GPIO_OUT & ~(GPIO_USB_RST_N | GPIO_UHUB_RST_N);
    usb2513_reset_hw_default(gpio_keep);
    TIMER_GPIO_OUT = gpio_keep | GPIO_UHUB_RST_N | GPIO_USB_RST_N;
    delay_ms(20u);

    ISP_REG(ISP_HW_MODE_CTRL) = 0x00000000u;
    bus->chip_id = ISP_REG(ISP_CHIP_ID);
    id16 = (uint16_t)(bus->chip_id & 0xFFFFu);
    log_str("ISP=");
    log_hex32(bus->chip_id);
    log_str("\r\n");
    if (id16 != 0x1760u && id16 != 0x1761u) return -2;

    ISP_REG(ISP_SCRATCH) = 0xA55A1234u;
    {
        uint32_t scr = ISP_REG(ISP_SCRATCH);
        if (scr != 0xA55A1234u) {
            log_str("ISP SCR=");
            log_hex32(scr);
            log_str("\r\n");
            return -3;
        }
    }

    ISP_REG(ISP_SW_RESET) = 0x00000001u;
    delay_ms(20u);
    ISP_REG(ISP_HW_MODE_CTRL) = 0x00000000u;
    ISP_REG(ISP_HW_MODE_CTRL) = 0x80000000u;
    delay_ms(10u);
    ISP_REG(ISP_HW_MODE_CTRL) = 0x00000000u;

    ISP_REG(ISP_PORT1_CTRL) = 0xFFFF0000u;
    ISP_REG(ISP_PORT1_CTRL) = 0x0000041Eu;

    ISP_REG(ISP_USBCMD) = 0x00000002u;
    for (t = 0; t < 50 && (ISP_REG(ISP_USBCMD) & 2u); t++) delay_ms(1u);
    ISP_REG(ISP_USBCMD)     = 0x00000001u;
    ISP_REG(ISP_CONFIGFLAG) = 0x00000001u;
    ISP_REG(ISP_ISO_SKIP)   = 0xFFFFFFFFu;
    ISP_REG(ISP_INT_SKIP)   = 0xFFFFFFFFu;
    ISP_REG(ISP_ATL_SKIP)   = 0xFFFFFFFFu;
    ISP_REG(ISP_INT_LAST)   = 1u;
    ISP_REG(ISP_ATL_LAST)   = 1u;

    ISP_REG(ISP_PORTSC1) |= (1u << 12);
    delay_ms(50u);

    return isp_usb_scan_bus(bus);
}
