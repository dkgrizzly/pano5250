/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room IBM 3488 multi-session & split-screen compositor */

#include "pano5250_sessions.h"

void session_mgr_init(session_mgr_t *sm, ds5250_model_t model, pano5250_cp_t cp)
{
    uint8_t i;
    for (i = 0; i < PANO5250_MAX_SESSIONS; i++) {
        ds5250_init(&sm->sessions[i], model, cp);
    }
    sm->head0_sess   = 0u;
    sm->head1_sess   = (PANO5250_MAX_SESSIONS > 1) ? 1u : 0u;
    sm->split_en     = 0u;
    sm->split_row    = 12u;
    sm->split_sess_b = (PANO5250_MAX_SESSIONS > 1) ? 1u : 0u;
    sm->active_head  = 0u;
}

void session_mgr_jump(session_mgr_t *sm, uint8_t head, uint8_t sess_idx)
{
    if (sess_idx >= PANO5250_MAX_SESSIONS) return;
    if (head == 0u) sm->head0_sess = sess_idx;
    else sm->head1_sess = sess_idx;
}

void session_mgr_set_split(session_mgr_t *sm, uint8_t en, uint8_t split_row, uint8_t sess_b)
{
    sm->split_en = en ? 1u : 0u;
    if (split_row >= 4u && split_row <= 20u) sm->split_row = split_row;
    if (sess_b < PANO5250_MAX_SESSIONS) sm->split_sess_b = sess_b;
}

void session_mgr_render_head(const session_mgr_t *sm, uint8_t head, uint16_t *cell_ram)
{
    uint8_t sidx = (head == 0u) ? sm->head0_sess : sm->head1_sess;
    const ds5250_t *ds_a = &sm->sessions[sidx];
    if (head == 0u && sm->split_en && !ds_a->mode_132) {
        const ds5250_t *ds_b = &sm->sessions[sm->split_sess_b];
        ds5250_render_to_cells(ds_a, cell_ram, 0u, sm->split_row);
        ds5250_render_to_cells(ds_b, cell_ram, sm->split_row,
                               (uint8_t)(ds_a->rows - sm->split_row));
    } else {
        ds5250_render_to_cells(ds_a, cell_ram, 0u, ds_a->rows);
    }
}
