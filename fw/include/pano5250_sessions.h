/* SPDX-License-Identifier: MIT */
/* Pano5250 — IBM 3488 multi-session manager (4 on G1, 8 on G2/DZ22-2) */

#ifndef PANO5250_SESSIONS_H
#define PANO5250_SESSIONS_H

#include "pano5250_ds5250.h"

#ifndef PANO5250_MAX_SESSIONS
#define PANO5250_MAX_SESSIONS 8
#endif

typedef struct {
    ds5250_t sessions[PANO5250_MAX_SESSIONS];
    uint8_t  head0_sess;
    uint8_t  head1_sess;
    uint8_t  split_en;
    uint8_t  split_row;
    uint8_t  split_sess_b;
    uint8_t  active_head;
} session_mgr_t;

void session_mgr_init(session_mgr_t *sm, ds5250_model_t model, pano5250_cp_t cp);
void session_mgr_jump(session_mgr_t *sm, uint8_t head, uint8_t sess_idx);
void session_mgr_set_split(session_mgr_t *sm, uint8_t en, uint8_t split_row, uint8_t sess_b);
void session_mgr_render_head(const session_mgr_t *sm, uint8_t head, uint16_t *cell_ram);

#endif /* PANO5250_SESSIONS_H */
