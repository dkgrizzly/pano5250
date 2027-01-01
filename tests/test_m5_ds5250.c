/* SPDX-License-Identifier: MIT */
/* Pano5250 — Host unit tests for M5 5250 Data Stream, ENPTUI & Multi-Session */

#include <stdio.h>
#include <string.h>
#include "pano5250_sessions.h"

static int fails = 0;

static void check(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        fails++;
    }
}

int main(void)
{
    session_mgr_t sm;
    uint16_t cell_ram[4096];
    uint8_t reply[128];
    int rlen;
    ds5250_t *ds;

    session_mgr_init(&sm, DS_MODEL_3488, CP_037);
    ds = &sm.sessions[0];

    /* 1. Clear Unit + WTD sign-on with input field, ND password field, ENPTUI window + button */
    {
        uint8_t stream[] = {
            0x04, 0x40,                               /* Clear Unit 24x80 */
            0x04, 0x11, 0x20, 0x06,                   /* WTD: unlock kbd + bell */
            0x11, 0x01, 0x05, 0xC1, 0xC2, 0xC3,       /* SBA (1,5) "ABC" */
            0x11, 0x02, 0x02,                         /* SBA (2,2) */
            0x1D, 0x40, 0x00, 0x24, 0x00, 0x08,       /* SF: 8-byte UL field */
            0x11, 0x03, 0x02,                         /* SBA (3,2) */
            0x1D, 0x40, 0x00, 0x27, 0x00, 0x06,       /* SF: 6-byte ND password field */
            0x13, 0x02, 0x03,                         /* IC (2,3) */
            0x15, 0x00, 0x07, 0x01, 5, 10, 12, 40,    /* WDSF window */
            0x15, 0x00, 0x09, 0x02, 10, 15, 20, 0x31, 'O', 'K' /* WDSF button PF1 */
        };
        ds5250_process(ds, stream, (uint16_t)sizeof(stream));
        check("bell pending", ds->bell_pending == 1u);
        check("field count", ds->field_count == 2u);
        check("pw non-display", ds->fields[1].non_disp == 1u);
        check("win active", ds->win_active == 1u);
        check("btn count", ds->btn_count == 1u);
    }

    /* 2. Type into field 0 and submit with Enter AID */
    {
        pano5250_key_event_t k;
        k.kind = KEY_ACT_CHAR; k.value = 'U';
        ds5250_handle_key(ds, k, reply, sizeof(reply));
        k.value = 'S';
        ds5250_handle_key(ds, k, reply, sizeof(reply));
        k.kind = KEY_ACT_AID; k.value = AID_ENTER;
        rlen = ds5250_handle_key(ds, k, reply, sizeof(reply));
        check("MDT reply len", rlen == 3 + 3 + 8);
        check("MDT AID Enter", reply[2] == AID_ENTER);
        check("MDT locks kbd", ds->kbd_locked == 1u);
        check("MDT char U", pano5250_ebcdic_to_glyph(CP_037, reply[6]) == 'U');
        check("MDT char S", pano5250_ebcdic_to_glyph(CP_037, reply[7]) == 'S');
        /* Subsequent AID while locked must be ignored */
        rlen = ds5250_handle_key(ds, k, reply, sizeof(reply));
        check("locked AID ignored", rlen == 0);
        ds->kbd_locked = 0u;
    }

    /* 3. ENPTUI mouse click on OK button emits PF1 AID */
    rlen = ds5250_handle_mouse_click(ds, 10, 16, reply, sizeof(reply));
    check("ENPTUI btn click", rlen >= 3 && reply[2] == AID_PF1);

    /* 4. Render to M0 cell RAM and verify glyph + window corner */
    ds5250_render_to_cells(ds, cell_ram, 0, ds->rows);
    check("cell 'A' rendered", (cell_ram[4] & 0xFFu) == 'A');
    check("ENPTUI TL corner", (cell_ram[5 * 80 + 10] & 0xFFu) == 0x82u);

    /* 5. Save/Restore screen */
    {
        uint8_t save_cmd[2] = {0x04, 0x02};
        uint8_t clr_cmd[2]  = {0x04, 0x40};
        uint8_t rest_cmd[2] = {0x04, 0x12};
        ds5250_process(ds, save_cmd, 2);
        ds5250_process(ds, clr_cmd, 2);
        check("cleared screen", ds->ebcdic[4] == 0x40u);
        ds5250_process(ds, rest_cmd, 2);
        check("restored screen", ds->ebcdic[4] == 0xC1u);
    }

    /* 6. Clear Unit Alternate 27x132 + Query Reply */
    {
        uint8_t alt_cmd[2] = {0x04, 0x20};
        uint8_t wsf_cmd[4] = {0x04, 0xF3, 0x00, 0x05};
        ds5250_process(ds, alt_cmd, 2);
        check("27x132 mode", ds->mode_132 == 1u && ds->rows == 27u && ds->cols == 132u);
        check("WSF query ready", ds5250_process(ds, wsf_cmd, 4) == 1 && ds->query_reply_len > 40u);
    }

    /* 7. Split-screen & dual-head */
    {
        uint8_t clr0[2] = {0x04, 0x40};
        uint8_t w1[6]   = {0x04, 0x11, 0x00, 0x00, 0xD1, 0xD2}; /* "JK" at (0,0) */
        uint8_t w2[9]   = {0x04, 0x11, 0x00, 0x00, 0x11, 13, 1, 0xE7, 0xE8}; /* "XY" at row 12 */
        ds5250_process(&sm.sessions[0], clr0, 2);
        ds5250_process(&sm.sessions[0], w1, 6);
        ds5250_process(&sm.sessions[1], clr0, 2);
        ds5250_process(&sm.sessions[1], w2, 9);
        session_mgr_set_split(&sm, 1, 12, 1);
        session_mgr_render_head(&sm, 0, cell_ram);
        check("split top sess0", (cell_ram[0] & 0xFFu) == 'J');
        check("split bot sess1", (cell_ram[12 * 80] & 0xFFu) == 'X');
    }

    /* 8. Default cursor placement without IC + output-only field skipped + TAB/BACKTAB */
    {
        uint8_t no_ic[] = {
            0x04, 0x40,                               /* Clear Unit 24x80 */
            0x04, 0x11, 0x20, 0x02,                   /* WTD: unlock kbd, NO IC */
            0x11, 0x02, 0x05,                         /* SBA (2,5) */
            0x1D, 0x00, 0x00, 0x20, 0x00, 0x04,       /* output-only? Wait: test bypass bit */
            0x11, 0x05, 0x10,                         /* SBA (5,16) */
            0x1D, 0x60, 0x00, 0x20, 0x00, 0x04,       /* bypass field (FFW 0x6000) */
            0x11, 0x10, 0x12,                         /* SBA (16,18) */
            0x1D, 0x40, 0x00, 0x24, 0x00, 0x08,       /* input field 1 at (16,19) -> 0-based (15,18) */
            0x11, 0x12, 0x12,                         /* SBA (18,18) */
            0x1D, 0x40, 0x00, 0x24, 0x00, 0x08        /* input field 2 at (18,19) -> 0-based (17,18) */
        };
        pano5250_key_event_t k;
        ds5250_process(ds, no_ic, (uint16_t)sizeof(no_ic));
        check("default cur row (no IC)", ds->cur_row == 15u);
        check("default cur col (no IC)", ds->cur_col == 18u);
        k.kind = KEY_ACT_TAB; k.value = 0u;
        ds5250_handle_key(ds, k, reply, sizeof(reply));
        check("TAB advances to field 2", ds->cur_row == 17u && ds->cur_col == 18u);
        k.kind = KEY_ACT_BACKTAB;
        ds5250_handle_key(ds, k, reply, sizeof(reply));
        check("BACKTAB returns to field 1", ds->cur_row == 15u && ds->cur_col == 18u);
    }

    /* 9. Lengthless QCONSOLE SF (password nulls + space-filled field) */
    {
        uint8_t qc[] = {
            0x04, 0x40,                               /* Clear Unit 24x80 */
            0x04, 0x11, 0x20, 0x02,                   /* WTD: unlock kbd */
            0x11, 0x07, 0x16,                         /* SBA (7,22) */
            0x1D, 0x40, 0x00, 0x27,                   /* lengthless ND field */
            0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00,             /* 10 null bytes */
            0x20,                                     /* terminating attr */
            0x11, 0x04, 0x08,                         /* SBA (4,8) */
            0x1D, 0x40, 0x00, 0x24,                   /* lengthless UL field */
            0x40, 0x40, 0x40, 0x40, 0x40, 0x40,
            0x40, 0x40, 0x40, 0x40, 0x40, 0x40,       /* 12 space bytes */
            0x11, 0x04, 0x49,                         /* terminating SBA */
            0x13, 0x07, 0x17                          /* IC (7,23) */
        };
        const char *pw = "SECOFR";
        const uint8_t exp[6] = {0xE2, 0xC5, 0xC3, 0xD6, 0xC6, 0xD9};
        pano5250_key_event_t k;
        int i;
        ds5250_process(ds, qc, (uint16_t)sizeof(qc));
        check("qc field count", ds->field_count == 2u);
        check("qc pw len 10", ds->fields[0].length == 10u);
        check("qc ul len 12", ds->fields[1].length == 12u);
        k.kind = KEY_ACT_CHAR;
        for (i = 0; i < 6; i++) {
            k.value = (uint8_t)pw[i];
            ds5250_handle_key(ds, k, reply, sizeof(reply));
        }
        k.kind = KEY_ACT_AID; k.value = AID_ENTER;
        rlen = ds5250_handle_key(ds, k, reply, sizeof(reply));
        check("qc pw reply len", rlen == 3 + 3 + 10);
        check("qc pw SECOFR cp037", memcmp(reply + 6, exp, 6) == 0);
        check("qc pw null padded", reply[12] == 0x00u && reply[15] == 0x00u);
    }

    /* 10. WTD CC1/CC2 keyboard lock, message waiting, READ_MDT unlock, and CMD_ROLL chaining */
    {
        uint8_t lock_only[] = {0x04, 0x11, 0x20, 0x00}; /* CC1=0x20 lock, CC2=0x00 */
        uint8_t unlock_only[] = {0x04, 0x11, 0x20, 0x02}; /* CC1=0x20 lock, CC2=0x02 unlock */
        uint8_t msg_on[] = {0x04, 0x11, 0x00, 0x08}; /* CC2=0x08 msg wait ON */
        uint8_t msg_off[] = {0x04, 0x11, 0x00, 0x10}; /* CC2=0x10 msg wait OFF */
        uint8_t read_mdt[] = {0x04, 0x52, 0x00, 0x00};
        uint8_t roll_wtd[] = {
            0x04, 0x40,                               /* Clear Unit */
            0x04, 0x23, 0x01, 0x00,                   /* ROLL (2 params) */
            0x04, 0x11, 0x20, 0x02,                   /* Chained WTD unlock */
            0x11, 0x01, 0x01, 0xD6, 0xD2              /* SBA (1,1) "OK" */
        };
        uint8_t wsf_non_query[] = {
            0x04, 0xF3, 0x00, 0x04, 0x00, 0x01,       /* Non-query WSF (len=4) */
            0x04, 0x11, 0x20, 0x02, 0x11, 0x01, 0x01, 0xE7 /* "X" */
        };
        int qr;

        ds5250_process(ds, lock_only, sizeof(lock_only));
        check("CC1=0x20 CC2=0x00 locks kbd", ds->kbd_locked == 1u);
        check("CC2=0x00 keeps msg_wait off", ds->msg_wait == 0u);

        ds5250_process(ds, unlock_only, sizeof(unlock_only));
        check("CC2=0x02 unlocks kbd", ds->kbd_locked == 0u);
        check("CC2=0x02 keeps msg_wait off", ds->msg_wait == 0u);

        ds5250_process(ds, msg_on, sizeof(msg_on));
        check("CC2=0x08 sets msg_wait", ds->msg_wait == 1u);
        ds5250_process(ds, msg_off, sizeof(msg_off));
        check("CC2=0x10 clears msg_wait", ds->msg_wait == 0u);

        ds->kbd_locked = 1u;
        ds5250_process(ds, read_mdt, sizeof(read_mdt));
        check("READ_MDT unlocks kbd", ds->kbd_locked == 0u);

        ds5250_process(ds, roll_wtd, sizeof(roll_wtd));
        check("ROLL chained WTD OK", ds->ebcdic[0] == 0xD6u && ds->ebcdic[1] == 0xD2u);

        qr = ds5250_process(ds, wsf_non_query, sizeof(wsf_non_query));
        check("non-query WSF no reply and chained", qr == 0 && ds->ebcdic[0] == 0xE7u);
    }

    printf("Pano5250 M5 5250/ENPTUI/Sessions test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
