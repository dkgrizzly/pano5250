/* SPDX-License-Identifier: MIT */
/* Pano5250 — Boot and Full Report Protocol USB HID Parser & Decoder */
/* Adapted from David Kuder's G1 USB HID implementation and relicensed under MIT. */

#include "hid_report.h"

#define HID_ITEM_TYPE_MAIN   0u
#define HID_ITEM_TYPE_GLOBAL 1u
#define HID_ITEM_TYPE_LOCAL  2u

#define HID_MAIN_INPUT       0x8u
#define HID_MAIN_OUTPUT      0x9u

#define HID_GLOBAL_USAGE_PAGE 0x0u
#define HID_GLOBAL_LOG_MIN    0x1u
#define HID_GLOBAL_LOG_MAX    0x2u
#define HID_GLOBAL_REP_SIZE   0x7u
#define HID_GLOBAL_REP_ID     0x8u
#define HID_GLOBAL_REP_COUNT  0x9u
#define HID_GLOBAL_PUSH       0xAu
#define HID_GLOBAL_POP        0xBu

#define HID_LOCAL_USAGE       0x0u
#define HID_LOCAL_USAGE_MIN   0x1u
#define HID_LOCAL_USAGE_MAX   0x2u

#define HID_PAGE_GENERIC_DESKTOP 0x01u
#define HID_PAGE_KEYBOARD        0x07u
#define HID_PAGE_LEDS            0x08u
#define HID_PAGE_BUTTON          0x09u
#define HID_PAGE_DIGITIZER       0x0Du

#define HID_MAX_LOCAL_USAGES 32u
#define HID_GLOBAL_STACK_MAX 4u

typedef struct {
    uint32_t usage_page;
    int32_t  logical_min;
    int32_t  logical_max;
    uint32_t report_size;
    uint32_t report_count;
    uint8_t  report_id;
} hid_global_state_t;

typedef struct {
    uint32_t usages[HID_MAX_LOCAL_USAGES];
    uint16_t usage_count;
    uint32_t usage_min;
    uint32_t usage_max;
    uint8_t  has_range;
} hid_local_state_t;

static void hid_memzero(void *p, uint32_t n)
{
    uint8_t *b = (uint8_t *)p;
    uint32_t i;
    for (i = 0u; i < n; i++) b[i] = 0u;
}

static uint32_t read_le_uint(const uint8_t *p, uint8_t sz)
{
    uint32_t v = 0u;
    uint8_t i;
    for (i = 0u; i < sz; i++) v |= ((uint32_t)p[i]) << (8u * i);
    return v;
}

static int32_t read_le_sint(const uint8_t *p, uint8_t sz)
{
    uint32_t v = read_le_uint(p, sz);
    if (sz == 1u && (v & 0x80u))        v |= 0xFFFFFF00u;
    else if (sz == 2u && (v & 0x8000u)) v |= 0xFFFF0000u;
    return (int32_t)v;
}

static uint32_t local_usage_at(const hid_local_state_t *loc, uint32_t idx, uint16_t global_page)
{
    uint32_t u = 0u;
    if (loc->has_range) {
        uint32_t span = (loc->usage_max >= loc->usage_min) ? (loc->usage_max - loc->usage_min) : 0u;
        uint32_t off  = (idx <= span) ? idx : span;
        u = loc->usage_min + off;
    } else if (loc->usage_count > 0u) {
        u = (idx < loc->usage_count) ? loc->usages[idx] : loc->usages[loc->usage_count - 1u];
    } else {
        return 0u;
    }
    if ((u >> 16) == 0u) u |= ((uint32_t)global_page << 16);
    return u;
}

static hid_input_report_t *find_or_alloc_report(hid_device_caps_t *caps, uint8_t report_id)
{
    uint8_t i;
    for (i = 0u; i < caps->report_count; i++) {
        if (caps->reports[i].report_id == report_id) return &caps->reports[i];
    }
    if (caps->report_count >= HID_MAX_REPORTS) {
        for (i = 0u; i < caps->report_count; i++) {
            if (caps->reports[i].kinds == 0u) {
                hid_input_report_t *r = &caps->reports[i];
                hid_memzero(r, (uint32_t)sizeof(*r));
                r->report_id = report_id;
                return r;
            }
        }
        return 0;
    }
    {
        hid_input_report_t *r = &caps->reports[caps->report_count++];
        hid_memzero(r, (uint32_t)sizeof(*r));
        r->report_id = report_id;
        return r;
    }
}

#ifndef HID_NO_MOUSE
static void record_field(hid_field_t *f, uint16_t bit_off, uint8_t bit_sz, const hid_global_state_t *g)
{
    f->logical_min = g->logical_min;
    f->logical_max = (g->logical_max >= g->logical_min) ? g->logical_max : g->logical_min;
    f->bit_offset  = bit_off;
    f->bit_size    = bit_sz;
    f->flags       = (uint8_t)(HID_FIELD_PRESENT | ((g->logical_min < 0) ? HID_FIELD_SIGNED : 0u));
}
#endif

static void parse_input_item(hid_device_caps_t *caps,
                             const hid_global_state_t *g,
                             const hid_local_state_t *loc,
                             uint32_t flags)
{
    hid_input_report_t *rep;
    uint16_t bit_base, gpage;
    uint32_t field_bits, i;
    int is_const, is_variable;
#ifndef HID_NO_MOUSE
    int is_relative;
#endif

    if (g->report_size == 0u || g->report_count == 0u || g->report_size > 32u || g->report_count > 512u) {
        return;
    }
    rep = find_or_alloc_report(caps, g->report_id);
    if (!rep) return;

    if (g->report_id != 0u) {
        caps->has_report_ids = 1u;
        if (rep->total_bits < 8u) rep->total_bits = 8u;
    }

    bit_base   = rep->total_bits;
    field_bits = g->report_size * g->report_count;
    if ((uint32_t)rep->total_bits + field_bits > 4096u) return;
    rep->total_bits = (uint16_t)(rep->total_bits + field_bits);

    is_const    = (flags & 0x01u) != 0u;
    is_variable = (flags & 0x02u) != 0u;
#ifndef HID_NO_MOUSE
    is_relative = (flags & 0x04u) != 0u;
#endif
    if (is_const) return;

    gpage = (uint16_t)(g->usage_page & 0xFFFFu);

    if (!is_variable && gpage == HID_PAGE_KEYBOARD && g->report_size == 8u) {
        uint32_t cnt = (g->report_count > HID_MAX_KEY_ARRAY) ? HID_MAX_KEY_ARRAY : g->report_count;
        if (rep->key_array_count == 0u) {
            rep->key_array_bit_offset = bit_base;
            rep->key_array_count      = (uint8_t)cnt;
            rep->kinds |= HID_CAP_KEYBOARD;
        }
        return;
    }

    if (is_variable && gpage == HID_PAGE_KEYBOARD && g->report_size == 1u) {
        uint32_t first_u = local_usage_at(loc, 0u, gpage) & 0xFFFFu;
        if (first_u == 0xE0u && g->report_count >= 8u && !rep->has_mod_bits) {
            rep->has_mod_bits   = 1u;
            rep->mod_bit_offset = bit_base;
            rep->kinds |= HID_CAP_KEYBOARD;
            return;
        }
        if (first_u <= 0x04u && g->report_count >= 48u && !rep->nkro_present) {
            uint16_t cnt = (uint16_t)((g->report_count > 256u) ? 256u : g->report_count);
            rep->nkro_present    = 1u;
            rep->nkro_usage_min  = (uint8_t)first_u;
            rep->nkro_bit_offset = bit_base;
            rep->nkro_bit_count  = cnt;
            rep->kinds |= HID_CAP_KEYBOARD;
            return;
        }
    }

    if (!is_variable) return;

    for (i = 0u; i < g->report_count; i++) {
        uint16_t off  = (uint16_t)(bit_base + i * g->report_size);
        uint8_t  bsz  = (uint8_t)g->report_size;
        uint32_t full = local_usage_at(loc, i, gpage);
        uint16_t page = (uint16_t)(full >> 16);
        uint16_t u    = (uint16_t)(full & 0xFFFFu);

        if (page == HID_PAGE_KEYBOARD) {
            if (u == 0xE0u && bsz == 1u && !rep->has_mod_bits && (i + 8u <= g->report_count)) {
                rep->has_mod_bits   = 1u;
                rep->mod_bit_offset = off;
                rep->kinds |= HID_CAP_KEYBOARD;
            }
#ifndef HID_NO_MOUSE
        } else if (page == HID_PAGE_BUTTON && bsz == 1u) {
            if (u >= 1u && u <= HID_MAX_BUTTONS) {
                uint8_t btn_idx = (uint8_t)(u - 1u);
                if (rep->button_count <= btn_idx) rep->button_count = (uint8_t)(btn_idx + 1u);
                rep->button_bit_offset[btn_idx] = off;
                if (!(rep->kinds & HID_CAP_TABLET_ABS)) rep->kinds |= HID_CAP_MOUSE_REL;
            }
        } else if (page == HID_PAGE_DIGITIZER && u == 0x42u && bsz == 1u) {
            rep->tip_bit_offset = off;
            rep->tip_present    = 1u;
            rep->kinds |= HID_CAP_TABLET_ABS;
        } else if (page == HID_PAGE_GENERIC_DESKTOP) {
            if (u == 0x30u) {
                record_field(&rep->axis_x, off, bsz, g);
                if (is_relative) {
                    rep->kinds |= HID_CAP_MOUSE_REL;
                } else {
                    rep->kinds = (uint8_t)((rep->kinds & ~HID_CAP_MOUSE_REL) | HID_CAP_TABLET_ABS);
                }
            } else if (u == 0x31u) {
                record_field(&rep->axis_y, off, bsz, g);
                if (is_relative) {
                    rep->kinds |= HID_CAP_MOUSE_REL;
                } else {
                    rep->kinds = (uint8_t)((rep->kinds & ~HID_CAP_MOUSE_REL) | HID_CAP_TABLET_ABS);
                }
            } else if (u == 0x38u) {
                rep->wheel_bit_offset = off;
                rep->wheel_bit_size   = bsz;
                rep->wheel_flags      = (uint8_t)(HID_FIELD_PRESENT | ((g->logical_min < 0) ? HID_FIELD_SIGNED : 0u));
                rep->kinds |= HID_CAP_MOUSE_REL;
            }
#endif
        }
    }
}

#ifndef HID_NO_LED_OUT
static void parse_output_item(hid_device_caps_t *caps,
                              const hid_global_state_t *g,
                              const hid_local_state_t *loc,
                              uint32_t flags)
{
    uint16_t gpage, base;
    uint32_t fbits, i;
    int is_const, is_variable;

    if (g->report_size == 0u || g->report_count == 0u || g->report_size > 8u || g->report_count > 64u) {
        return;
    }
    gpage       = (uint16_t)(g->usage_page & 0xFFFFu);
    is_const    = (flags & 0x01u) != 0u;
    is_variable = (flags & 0x02u) != 0u;
    base        = caps->led_out_bits;
    if (g->report_id != 0u && (!caps->has_led_out || caps->led_report_id != g->report_id)) {
        caps->led_out_bits = 8u;
        base = 8u;
    }
    fbits = g->report_size * g->report_count;
    if (gpage == HID_PAGE_LEDS && !is_const && is_variable && g->report_size == 1u) {
        caps->has_led_out   = 1u;
        caps->led_report_id = g->report_id;
        for (i = 0u; i < g->report_count; i++) {
            uint32_t full = local_usage_at(loc, i, gpage);
            uint16_t u = (uint16_t)(full & 0xFFFFu);
            if ((full >> 16) == HID_PAGE_LEDS && u >= 1u && u <= 5u) {
                caps->led_bit_offset[u - 1u] = (uint16_t)(base + i);
            }
        }
        caps->led_out_bits = (uint16_t)(base + fbits);
    } else if (caps->has_led_out && caps->led_report_id == g->report_id) {
        caps->led_out_bits = (uint16_t)(base + fbits);
    }
}
#endif

int hid_parse_report_descriptor(const uint8_t *desc, uint16_t len, hid_device_caps_t *out)
{
    hid_global_state_t g;
    hid_global_state_t gstack[HID_GLOBAL_STACK_MAX];
    hid_local_state_t  loc;
    uint8_t sp = 0u, i;
    uint16_t pos = 0u;

    if (!desc || len == 0u || !out) return -1;
    hid_memzero(out, (uint32_t)sizeof(*out));
    hid_memzero(&g, (uint32_t)sizeof(g));
    hid_memzero(&loc, (uint32_t)sizeof(loc));

    while (pos < len) {
        uint8_t prefix = desc[pos++];
        uint8_t bsize, sz, btype, btag;
        const uint8_t *data;

        if (prefix == 0xFEu) {
            uint8_t dsz;
            if (pos + 2u > len) return -1;
            dsz = desc[pos];
            pos = (uint16_t)(pos + 2u);
            if ((uint32_t)pos + dsz > len) return -1;
            pos = (uint16_t)(pos + dsz);
            continue;
        }
        bsize = prefix & 0x03u;
        sz    = (bsize == 3u) ? 4u : bsize;
        btype = (prefix >> 2) & 0x03u;
        btag  = (prefix >> 4) & 0x0Fu;
        if ((uint32_t)pos + sz > len) return -1;
        data = &desc[pos];
        pos = (uint16_t)(pos + sz);

        if (btype == HID_ITEM_TYPE_GLOBAL) {
            switch (btag) {
            case HID_GLOBAL_USAGE_PAGE: g.usage_page   = read_le_uint(data, sz); break;
            case HID_GLOBAL_LOG_MIN:    g.logical_min  = read_le_sint(data, sz); break;
            case HID_GLOBAL_LOG_MAX:
                g.logical_max = read_le_sint(data, sz);
                if (g.logical_min >= 0 && g.logical_max < 0 && (sz == 1u || sz == 2u)) {
                    g.logical_max = (int32_t)read_le_uint(data, sz);
                }
                break;
            case HID_GLOBAL_REP_SIZE:   g.report_size  = read_le_uint(data, sz); break;
            case HID_GLOBAL_REP_ID:     g.report_id    = (uint8_t)(read_le_uint(data, sz) & 0xFFu); break;
            case HID_GLOBAL_REP_COUNT:  g.report_count = read_le_uint(data, sz); break;
            case HID_GLOBAL_PUSH:
                if (sp >= HID_GLOBAL_STACK_MAX) return -1;
                gstack[sp++] = g;
                break;
            case HID_GLOBAL_POP:
                if (sp == 0u) return -1;
                g = gstack[--sp];
                break;
            default:
                break;
            }
        } else if (btype == HID_ITEM_TYPE_LOCAL) {
            uint32_t val = read_le_uint(data, sz);
            if (btag == HID_LOCAL_USAGE) {
                if (loc.usage_count < HID_MAX_LOCAL_USAGES) loc.usages[loc.usage_count++] = val;
            } else if (btag == HID_LOCAL_USAGE_MIN) {
                loc.usage_min = val;
                loc.has_range = 1u;
            } else if (btag == HID_LOCAL_USAGE_MAX) {
                loc.usage_max = val;
                loc.has_range = 1u;
            }
        } else if (btype == HID_ITEM_TYPE_MAIN) {
            uint32_t mflags = read_le_uint(data, sz);
            if (btag == HID_MAIN_INPUT)       parse_input_item(out, &g, &loc, mflags);
#ifndef HID_NO_LED_OUT
            else if (btag == HID_MAIN_OUTPUT) parse_output_item(out, &g, &loc, mflags);
#endif
            hid_memzero(&loc, (uint32_t)sizeof(loc));
        }
    }

    for (i = 0u; i < out->report_count; i++) out->cap_flags |= out->reports[i].kinds;
    if (out->cap_flags == 0u) return -1;
    out->valid = 1u;
    return 0;
}

void hid_init_boot_keyboard(hid_device_caps_t *out)
{
    hid_input_report_t *r;
    if (!out) return;
    hid_memzero(out, (uint32_t)sizeof(*out));
    out->valid        = 1u;
    out->is_boot      = 1u;
    out->cap_flags    = HID_CAP_KEYBOARD | HID_CAP_BOOT_FALLBACK;
    out->report_count = 1u;
    r = &out->reports[0];
    r->kinds                = HID_CAP_KEYBOARD;
    r->total_bits           = 64u;
    r->has_mod_bits         = 1u;
    r->mod_bit_offset       = 0u;
    r->key_array_count      = 6u;
    r->key_array_bit_offset = 16u;
}

#ifndef HID_NO_MOUSE
void hid_init_boot_mouse(hid_device_caps_t *out)
{
    hid_input_report_t *r;
    if (!out) return;
    hid_memzero(out, (uint32_t)sizeof(*out));
    out->valid        = 1u;
    out->is_boot      = 1u;
    out->cap_flags    = HID_CAP_MOUSE_REL | HID_CAP_BOOT_FALLBACK;
    out->report_count = 1u;
    r = &out->reports[0];
    r->kinds                = HID_CAP_MOUSE_REL;
    r->total_bits           = 24u;
    r->button_count         = 3u;
    r->button_bit_offset[0] = 0u;
    r->button_bit_offset[1] = 1u;
    r->button_bit_offset[2] = 2u;
    r->axis_x.logical_min = -127; r->axis_x.logical_max = 127;
    r->axis_x.bit_offset = 8u;    r->axis_x.bit_size = 8u;
    r->axis_x.flags = HID_FIELD_PRESENT | HID_FIELD_SIGNED;
    r->axis_y.logical_min = -127; r->axis_y.logical_max = 127;
    r->axis_y.bit_offset = 16u;   r->axis_y.bit_size = 8u;
    r->axis_y.flags = HID_FIELD_PRESENT | HID_FIELD_SIGNED;
    r->wheel_bit_offset = 24u; r->wheel_bit_size = 8u;
    r->wheel_flags = HID_FIELD_PRESENT | HID_FIELD_SIGNED;
}
#endif

void hid_input_state_init(hid_input_state_t *st, const hid_device_caps_t *caps,
                          uint16_t screen_w, uint16_t screen_h)
{
    if (!st) return;
    hid_memzero(st, (uint32_t)sizeof(*st));
    if (caps) st->caps = *caps;
    st->screen_w = screen_w ? screen_w : 1280u;
    st->screen_h = screen_h ? screen_h : 1024u;
}

static uint32_t read_bits_u(const uint8_t *buf, uint16_t buf_len, uint16_t bit_off, uint8_t nbits)
{
    uint32_t v = 0u;
    uint8_t i;
    if (nbits == 0u || nbits > 32u || ((uint32_t)bit_off + nbits) > (uint32_t)buf_len * 8u) {
        return 0u;
    }
    for (i = 0u; i < nbits; i++) {
        uint16_t b = (uint16_t)(bit_off + i);
        v |= ((uint32_t)((buf[b >> 3] >> (b & 7u)) & 1u) << i);
    }
    return v;
}

#ifndef HID_NO_MOUSE
static int32_t read_bits_s(const uint8_t *buf, uint16_t buf_len, uint16_t bit_off, uint8_t nbits, uint8_t is_signed)
{
    uint32_t u;
    if (nbits == 0u || ((uint32_t)bit_off + nbits) > (uint32_t)buf_len * 8u) return 0;
    u = read_bits_u(buf, buf_len, bit_off, nbits);
    if (is_signed && nbits < 32u) {
        uint32_t sign_bit = 1u << (nbits - 1u);
        if (u & sign_bit) u |= ~(sign_bit - 1u);
    }
    return (int32_t)u;
}

static int32_t read_field_val(const uint8_t *buf, uint16_t buf_len, const hid_field_t *f)
{
    if (!(f->flags & HID_FIELD_PRESENT)) return 0;
    return read_bits_s(buf, buf_len, f->bit_offset, f->bit_size, (uint8_t)((f->flags & HID_FIELD_SIGNED) != 0u));
}

static uint16_t scale_abs_axis(int32_t val, int32_t lmin, int32_t lmax, uint16_t target_dim)
{
    uint32_t num, den, dst;
    if (target_dim <= 1u || lmax <= lmin) return 0u;
    if (val <= lmin) return 0u;
    if (val >= lmax) return (uint16_t)(target_dim - 1u);
    num = (uint32_t)(val - lmin);
    den = (uint32_t)(lmax - lmin);
    dst = (uint32_t)(target_dim - 1u);
    while (den > 65535u || num > 65535u) {
        num >>= 1;
        den >>= 1;
    }
    return den ? (uint16_t)((num * dst) / den) : 0u;
}
#endif

static int arr_contains(const uint8_t *arr, uint8_t cnt, uint8_t v)
{
    uint8_t i;
    for (i = 0u; i < cnt; i++) {
        if (arr[i] == v) return 1;
    }
    return 0;
}

static void arr_add_unique(uint8_t *arr, uint8_t *cnt, uint8_t u)
{
    if (u < 0x04u || *cnt >= HID_MAX_ACTIVE_KEYS) return;
    if (!arr_contains(arr, *cnt, u)) arr[(*cnt)++] = u;
}

static void emit_evt(hid_decoded_evt_t *out, uint32_t max_out, uint32_t *cnt, const hid_decoded_evt_t *e)
{
    if (*cnt < max_out) out[(*cnt)++] = *e;
}

uint32_t hid_decode_report(hid_input_state_t *st, const uint8_t *report, uint16_t len,
                           hid_decoded_evt_t *out_events, uint32_t max_events)
{
    uint8_t rid, i;
    const hid_input_report_t *rep = 0;
    uint32_t ev_cnt = 0u;

    if (!st || !st->caps.valid || !report || len == 0u || !out_events || max_events == 0u) {
        return 0u;
    }
    rid = st->caps.has_report_ids ? report[0] : 0u;
    for (i = 0u; i < st->caps.report_count; i++) {
        if (st->caps.reports[i].report_id == rid) {
            rep = &st->caps.reports[i];
            break;
        }
    }
    if (!rep) return 0u;

    if (rep->kinds & HID_CAP_KEYBOARD) {
        uint8_t new_mods = 0u;
        uint8_t new_keys[HID_MAX_ACTIVE_KEYS];
        uint8_t new_cnt = 0u;
        int phantom = 0;

        if (rep->has_mod_bits) {
            new_mods = (uint8_t)read_bits_u(report, len, rep->mod_bit_offset, 8u);
        }
        if (rep->key_array_count > 0u) {
            uint8_t err_cnt = 0u;
            for (i = 0u; i < rep->key_array_count; i++) {
                uint8_t u = (uint8_t)read_bits_u(report, len,
                                (uint16_t)(rep->key_array_bit_offset + (uint16_t)i * 8u), 8u);
                if (u == 0x01u) err_cnt++;
                else if (u >= 0x04u) arr_add_unique(new_keys, &new_cnt, u);
            }
            if (err_cnt > 0u && err_cnt == rep->key_array_count) phantom = 1;
        }
        if (rep->nkro_present) {
            uint16_t bi;
            for (bi = 0u; bi < rep->nkro_bit_count; bi++) {
                if (read_bits_u(report, len, (uint16_t)(rep->nkro_bit_offset + bi), 1u)) {
                    uint16_t u = (uint16_t)(rep->nkro_usage_min + bi);
                    if (u >= 0xE0u && u <= 0xE7u) {
                        new_mods |= (uint8_t)(1u << (u - 0xE0u));
                    } else if (u <= 0xFFu) {
                        arr_add_unique(new_keys, &new_cnt, (uint8_t)u);
                    }
                }
            }
        }
        if (!phantom) {
            uint8_t mod_diff = (uint8_t)(st->active_mods ^ new_mods);
            uint8_t b;
            for (b = 0u; b < 8u; b++) {
                if (mod_diff & (1u << b)) {
                    hid_decoded_evt_t e;
                    hid_memzero(&e, (uint32_t)sizeof(e));
                    e.type   = HID_EVT_KEY;
                    e.down   = (new_mods & (1u << b)) ? 1u : 0u;
                    e.usage  = (uint8_t)(0xE0u + b);
                    e.mods   = new_mods;
                    e.is_mod = 1u;
                    emit_evt(out_events, max_events, &ev_cnt, &e);
                }
            }
            for (i = 0u; i < st->active_key_count; i++) {
                uint8_t u = st->active_keys[i];
                if (!arr_contains(new_keys, new_cnt, u)) {
                    hid_decoded_evt_t e;
                    hid_memzero(&e, (uint32_t)sizeof(e));
                    e.type  = HID_EVT_KEY;
                    e.down  = 0u;
                    e.usage = u;
                    e.mods  = new_mods;
                    emit_evt(out_events, max_events, &ev_cnt, &e);
                }
            }
            for (i = 0u; i < new_cnt; i++) {
                uint8_t u = new_keys[i];
                if (!arr_contains(st->active_keys, st->active_key_count, u)) {
                    hid_decoded_evt_t e;
                    hid_memzero(&e, (uint32_t)sizeof(e));
                    e.type  = HID_EVT_KEY;
                    e.down  = 1u;
                    e.usage = u;
                    e.mods  = new_mods;
                    emit_evt(out_events, max_events, &ev_cnt, &e);
                }
            }
            st->active_mods      = new_mods;
            st->active_key_count = new_cnt;
            for (i = 0u; i < new_cnt; i++) st->active_keys[i] = new_keys[i];
        }
    }

#ifndef HID_NO_MOUSE
    if (rep->kinds & (HID_CAP_MOUSE_REL | HID_CAP_TABLET_ABS)) {
        uint8_t btns = 0u, b;
        hid_decoded_evt_t e;
        for (b = 0u; b < rep->button_count && b < 8u; b++) {
            if (read_bits_u(report, len, rep->button_bit_offset[b], 1u)) {
                btns |= (uint8_t)(1u << b);
            }
        }
        if (rep->tip_present && read_bits_u(report, len, rep->tip_bit_offset, 1u) != 0u) {
            btns |= 1u;
        }
        hid_memzero(&e, (uint32_t)sizeof(e));
        e.type        = HID_EVT_MOUSE;
        e.buttons     = btns;
        e.has_buttons = (btns != st->last_buttons) ? 1u : 0u;
        if ((rep->kinds & HID_CAP_TABLET_ABS) &&
            (rep->axis_x.flags & HID_FIELD_PRESENT) &&
            (rep->axis_y.flags & HID_FIELD_PRESENT)) {
            int32_t ax = read_field_val(report, len, &rep->axis_x);
            int32_t ay = read_field_val(report, len, &rep->axis_y);
            e.is_abs     = 1u;
            e.dx         = (int16_t)scale_abs_axis(ax, rep->axis_x.logical_min, rep->axis_x.logical_max, st->screen_w);
            e.dy         = (int16_t)scale_abs_axis(ay, rep->axis_y.logical_min, rep->axis_y.logical_max, st->screen_h);
            e.has_motion = 1u;
        } else {
            e.dx = (int16_t)read_field_val(report, len, &rep->axis_x);
            e.dy = (int16_t)read_field_val(report, len, &rep->axis_y);
            if (rep->wheel_flags & HID_FIELD_PRESENT) {
                e.wheel_v = (int16_t)read_bits_s(report, len, rep->wheel_bit_offset, rep->wheel_bit_size,
                                                 (uint8_t)((rep->wheel_flags & HID_FIELD_SIGNED) != 0u));
            }
            e.has_motion = (e.dx != 0 || e.dy != 0) ? 1u : 0u;
        }
        if (e.has_motion || e.has_buttons || e.wheel_v != 0) {
            st->last_buttons = btns;
            emit_evt(out_events, max_events, &ev_cnt, &e);
        }
    }
#endif

    return ev_cnt;
}

#ifndef HID_REPORT_HOST_ONLY
#ifndef ISP_USB_NO_LOG
static void log_hex2(isp_usb_log_fn_t log_fn, uint8_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    char s[3];
    if (!log_fn) return;
    s[0] = hex[(v >> 4) & 0xFu];
    s[1] = hex[v & 0xFu];
    s[2] = '\0';
    log_fn(s);
}
#endif

uint8_t hid_bus_attach_all(hid_bus_mgr_t *mgr, isp_usb_bus_t *bus,
                           uint16_t screen_w, uint16_t screen_h,
                           uint8_t *rdesc_buf, uint16_t rdesc_max,
                           isp_usb_log_fn_t log_fn)
{
    uint8_t d, e;

    hid_memzero(mgr, (uint32_t)sizeof(*mgr));
    isp_usb_int_in_clear_slots(bus);

    /* Phase 1: complete all EP0 control transfers before arming any INT IN PTDs */
    for (d = 0u; d < bus->dev_count; d++) {
        isp_usb_dev_t *dev = &bus->devs[d];
        if (dev->addr == 0u || !dev->has_hid) continue;
        for (e = 0u; e < dev->hid_ep_count && mgr->slot_count < HID_MAX_SLOTS; e++) {
            isp_usb_hid_ep_t *ep = &dev->hid_eps[e];
            hid_device_caps_t caps;
            uint8_t have_caps = 0u;
            uint16_t req_len;
            int rlen;

            req_len = (ep->rdesc_len > 0u && ep->rdesc_len <= rdesc_max)
                      ? ep->rdesc_len : rdesc_max;
            rlen = isp_usb_ctrl_xfer(bus, dev, 0x81u, 0x06u, 0x2200u, ep->iface, rdesc_buf, req_len);
            if (rlen <= 0) {
                rlen = isp_usb_ctrl_xfer(bus, dev, 0x81u, 0x06u, 0x2200u, ep->iface, rdesc_buf, req_len);
            }
#ifdef HID_NO_MOUSE
            if (rlen > 0 && hid_parse_report_descriptor(rdesc_buf, (uint16_t)rlen, &caps) == 0 &&
                (caps.cap_flags & HID_CAP_KEYBOARD) != 0u) {
                have_caps = 1u;
            }
            if (!have_caps && ep->subclass == 1u && ep->proto == 1u) {
                (void)isp_usb_ctrl_xfer(bus, dev, 0x21u, 0x0Bu, 0u, ep->iface, 0, 0u);
                hid_init_boot_keyboard(&caps);
                have_caps = 1u;
            }
#else
            if (rlen > 0 && hid_parse_report_descriptor(rdesc_buf, (uint16_t)rlen, &caps) == 0) {
                have_caps = 1u;
            }
            if (!have_caps && ep->subclass == 1u && (ep->proto == 1u || ep->proto == 2u)) {
                (void)isp_usb_ctrl_xfer(bus, dev, 0x21u, 0x0Bu, 0u, ep->iface, 0, 0u);
                if (ep->proto == 1u) hid_init_boot_keyboard(&caps);
                else                 hid_init_boot_mouse(&caps);
                have_caps = 1u;
            }
#endif
            if (!have_caps) continue;
            (void)isp_usb_ctrl_xfer(bus, dev, 0x21u, 0x0Au, 0u, ep->iface, 0, 0u);

            {
                uint8_t slot = mgr->slot_count++;
                hid_slot_ctx_t *ctx = &mgr->slots[slot];
                ctx->active  = 1u;
                ctx->dev_idx = d;
                ctx->ep_idx  = e;
                ctx->slot    = slot;
                hid_input_state_init(&ctx->state, &caps, screen_w, screen_h);

#ifdef ISP_USB_NO_LOG
                (void)log_fn;
#else
                if (log_fn) {
                    uint8_t ri;
                    log_fn("S");
                    log_hex2(log_fn, slot);
                    log_fn(" a=");
                    log_hex2(log_fn, dev->addr);
                    log_fn(" i=");
                    log_hex2(log_fn, ep->iface);
                    log_fn(caps.is_boot ? " B c=" : " R c=");
                    log_hex2(log_fn, caps.cap_flags);
                    log_fn(" e=");
                    log_hex2(log_fn, ep->ep_in);
                    log_fn(" r=");
                    log_hex2(log_fn, caps.report_count);
                    for (ri = 0u; ri < caps.report_count; ri++) {
                        const hid_input_report_t *rr = &caps.reports[ri];
                        log_fn(" [");
                        log_hex2(log_fn, rr->report_id);
                        log_fn(":");
                        log_hex2(log_fn, rr->kinds);
                        log_fn(":");
                        log_fn(rr->nkro_present ? "N" : (rr->key_array_count ? "K" : "-"));
                        log_fn("]");
                    }
                    log_fn("\r\n");
                }
#endif
            }
        }
    }

    /* Phase 2: arm all INT IN slots */
    for (d = 0u; d < mgr->slot_count; d++) {
        hid_slot_ctx_t *ctx = &mgr->slots[d];
        if (ctx->active) {
            (void)isp_usb_int_in_arm_slot(bus, &bus->devs[ctx->dev_idx], ctx->ep_idx, ctx->slot);
        }
    }
    return mgr->slot_count;
}

void hid_bus_poll(hid_bus_mgr_t *mgr, isp_usb_bus_t *bus,
                  hid_evt_cb_t cb, void *ctx_ptr)
{
    uint8_t s, i, burst;
    uint8_t rep[64];
    hid_decoded_evt_t evts[8];

    bus->poll_cnt++;
    for (s = 0u; s < mgr->slot_count; s++) {
        hid_slot_ctx_t *sc = &mgr->slots[s];
        if (!sc->active) continue;
        for (burst = 0u; burst < 4u; burst++) {
            int n = isp_usb_int_in_poll_slot(bus, &bus->devs[sc->dev_idx], sc->ep_idx, sc->slot,
                                             rep, (uint16_t)sizeof(rep));
            if (n <= 0) break;
            {
                uint32_t cnt = hid_decode_report(&sc->state, rep, (uint16_t)n, evts, 8u);
                for (i = 0u; i < (uint8_t)cnt; i++) {
                    if (cb) cb(ctx_ptr, sc->slot, &evts[i]);
                }
            }
        }
    }
}
#endif
