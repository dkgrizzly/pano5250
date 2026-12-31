/* SPDX-License-Identifier: MIT */
/* Pano5250 — IBM 5250 Data Stream Engine & ENPTUI API */

#ifndef PANO5250_DS5250_H
#define PANO5250_DS5250_H

#include <stdint.h>
#include "pano5250_ebcdic.h"
#include "pano5250_hid.h"

#ifndef DS5250_MAX_ROWS
#define DS5250_MAX_ROWS   27
#endif
#ifndef DS5250_MAX_COLS
#define DS5250_MAX_COLS   132
#endif
#define DS5250_MAX_CELLS  (DS5250_MAX_ROWS * DS5250_MAX_COLS)
#ifndef DS5250_MAX_FIELDS
#define DS5250_MAX_FIELDS 64
#endif
#ifndef DS5250_MAX_BTNS
#define DS5250_MAX_BTNS   16
#endif

typedef enum {
    DS_MODEL_5251_11 = 0,
    DS_MODEL_3179_2,
    DS_MODEL_3477_FC,
    DS_MODEL_3488
} ds5250_model_t;

typedef struct {
    uint16_t start_pos; /* row * cols + col */
    uint16_t length;
    uint16_t ffw;
    uint16_t fcw;
    uint8_t  mdt;
    uint8_t  bypass;
    uint8_t  non_disp;
} ds5250_field_t;

typedef struct {
    uint8_t active;
    uint8_t row;
    uint8_t col_start;
    uint8_t col_end;
    uint8_t aid;
    char    label[16];
} ds5250_btn_t;

typedef struct {
    ds5250_model_t model;
    pano5250_cp_t  codepage;
    uint8_t        rows;          /* 24 or 27 */
    uint8_t        cols;          /* 80 or 132 */
    uint8_t        mode_132;      /* 0 or 1 */
    uint8_t        cur_row;
    uint8_t        cur_col;
    uint8_t        ic_row;
    uint8_t        ic_col;
    uint8_t        need_default_cur;
    uint8_t        err_line[80];
    uint8_t        err_active;
    uint8_t        kbd_locked;
    uint8_t        msg_wait;
    uint8_t        insert_mode;
    uint8_t        bell_pending;
    uint8_t        win_active;
    uint8_t        win_r0, win_c0, win_r1, win_c1;
    uint8_t        ebcdic[DS5250_MAX_CELLS];
    uint8_t        attr[DS5250_MAX_CELLS];   /* M0 RTL cell attr byte */
#ifndef DS5250_NO_SAVE_BUF
    uint8_t        saved_ebcdic[DS5250_MAX_CELLS];
    uint8_t        saved_attr[DS5250_MAX_CELLS];
    uint8_t        has_saved;
#endif
    ds5250_field_t fields[DS5250_MAX_FIELDS];
    uint16_t       field_count;
    ds5250_btn_t   buttons[DS5250_MAX_BTNS];
    uint8_t        btn_count;
    uint8_t        query_reply[64];
    uint16_t       query_reply_len;
    uint8_t        oia_label[16];
} ds5250_t;

void ds5250_init(ds5250_t *ds, ds5250_model_t model, pano5250_cp_t cp);
void ds5250_clear_unit(ds5250_t *ds, uint8_t is_132);
int ds5250_process(ds5250_t *ds, const uint8_t *buf, uint16_t len);
int ds5250_handle_key(ds5250_t *ds, pano5250_key_event_t ev,
                      uint8_t *reply_out, uint16_t reply_max);
int ds5250_handle_mouse_click(ds5250_t *ds, uint8_t row, uint8_t col,
                              uint8_t *reply_out, uint16_t reply_max);
uint16_t ds5250_build_mdt_reply(const ds5250_t *ds, uint8_t aid,
                                uint8_t *out, uint16_t max_len);
void ds5250_render_to_cells(const ds5250_t *ds, uint16_t *cell_ram,
                            uint8_t start_row, uint8_t num_rows);

#endif /* PANO5250_DS5250_H */
