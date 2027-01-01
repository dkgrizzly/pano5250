/* SPDX-License-Identifier: MIT */
/* Pano5250 — Host unit tests for M2 IBM 3488 Setup Mode UI */

#include <stdio.h>
#include <string.h>
#include "pano5250_ui.h"

static int find_text(const uint16_t *cells, int row, const char *needle)
{
    char line[SETUP_COLS + 1];
    int c;
    for (c = 0; c < SETUP_COLS; c++) {
        line[c] = (char)(cells[row * SETUP_COLS + c] & 0xFFu);
    }
    line[SETUP_COLS] = '\0';
    return strstr(line, needle) != NULL;
}

static void type_str(setup_ui_t *ui, const char *s)
{
    while (*s != '\0') setup_ui_handle_char(ui, *s++);
}

int main(void)
{
    setup_ui_t ui;
    ptcf_config_t cfg;
    uint16_t cells[SETUP_ROWS * SETUP_COLS];
    int fails = 0;
    int i;

    setup_ui_init(&ui);
    setup_ui_render(&ui, cells);

    if (!find_text(cells, 1, " SETUP MODE ") || find_text(cells, 1, "IBM 3488") || find_text(cells, 1, "PANO5250")) {
        fprintf(stderr, "FAIL: title must be 'SETUP MODE' only\n");
        fails++;
    }
    if (!find_text(cells, 24, "SETUP")) {
        fprintf(stderr, "FAIL: missing OIA status\n");
        fails++;
    }

    /* Sessions page: edit Host IP and Host Port */
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    if (ui.page != SETUP_PAGE_SESSIONS) {
        fprintf(stderr, "FAIL: expected sessions page\n");
        fails++;
    }
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    for (i = 0; i < 16; i++) setup_ui_handle_key(&ui, SETUP_KEY_BACKSPACE);
    type_str(&ui, "192.168.10.20");
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    for (i = 0; i < 6; i++) setup_ui_handle_key(&ui, SETUP_KEY_BACKSPACE);
    type_str(&ui, "2324");
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    setup_ui_render(&ui, cells);
    if (!find_text(cells, 10, "192.168.10.20") || !find_text(cells, 12, "2324")) {
        fprintf(stderr, "FAIL: host IP/port edit did not render\n");
        fails++;
    }

    /* Network page: switch DHCP -> STATIC and edit IP / Netmask / Gateway / DNS */
    setup_ui_handle_key(&ui, SETUP_KEY_ESC);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* DHCP -> STATIC */
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);  /* Transport */
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);  /* IP Address */
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    for (i = 0; i < 16; i++) setup_ui_handle_key(&ui, SETUP_KEY_BACKSPACE);
    type_str(&ui, "10.0.0.55");
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);  /* Netmask */
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    for (i = 0; i < 16; i++) setup_ui_handle_key(&ui, SETUP_KEY_BACKSPACE);
    type_str(&ui, "255.255.255.0");
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    setup_ui_render(&ui, cells);
    if (!find_text(cells, 10, "10.0.0.55") || !find_text(cells, 12, "255.255.255.0")) {
        fprintf(stderr, "FAIL: static network edit did not render\n");
        fails++;
    }

    /* Display page: toggle Palette, Scanlines, and Debug OIA */
    setup_ui_handle_key(&ui, SETUP_KEY_ESC);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    if (ui.page != SETUP_PAGE_DISPLAY) {
        fprintf(stderr, "FAIL: expected display page\n");
        fails++;
    }
    setup_ui_handle_key(&ui, SETUP_KEY_RIGHT); /* palette -> GREEN P39 */
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* scanlines -> ON */
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* debug_oia -> ON */
    setup_ui_render(&ui, cells);
    if (!find_text(cells, 6, "GREEN P39") || !find_text(cells, 8, "ON") || !find_text(cells, 16, "ON")) {
        fprintf(stderr, "FAIL: display edits did not render\n");
        fails++;
    }

    /* Verify PTCF round-trip helper */
    ptcf_set_defaults(&cfg);
    setup_ui_sync_to_ptcf(&ui, &cfg);
    if (cfg.debug_oia != 1u || cfg.profiles[0].host_port != 2324u || cfg.static_ip[3] != 55u) {
        fprintf(stderr, "FAIL: PTCF sync mismatch\n");
        fails++;
    }

    /* Navigate back and into SNA/DLSw page */
    setup_ui_handle_key(&ui, SETUP_KEY_ESC);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* toggle PU 2.1 -> PU 2.0 */
    setup_ui_handle_key(&ui, SETUP_KEY_F10_SAVE);
    setup_ui_render(&ui, cells);
    if (!find_text(cells, 6, "PU 2.0") || !ui.save_req) {
        fprintf(stderr, "FAIL: SNA toggle or save flag\n");
        fails++;
    }

    /* Multi-session edit: Session 2 -> 3477-FC + custom DevName */
    setup_ui_handle_key(&ui, SETUP_KEY_ESC);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* Sessions page */
    setup_ui_handle_key(&ui, SETUP_KEY_RIGHT); /* Session slot 1 -> 2 */
    for (i = 0; i < 4; i++) setup_ui_handle_key(&ui, SETUP_KEY_DOWN); /* Device Name */
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    for (i = 0; i < 10; i++) setup_ui_handle_key(&ui, SETUP_KEY_BACKSPACE);
    type_str(&ui, "wide02");
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);  /* Model */
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* -> IBM-3477-FC */
    setup_ui_render(&ui, cells);
    if (!find_text(cells, 14, "WIDE02") || !find_text(cells, 16, "3477-FC")) {
        fprintf(stderr, "FAIL: session 2 edit did not render\n");
        fails++;
    }

    /* Printer page: enable, switch to RAW TCP 9100, set Printer IP & Queue */
    setup_ui_handle_key(&ui, SETUP_KEY_ESC);
    for (i = 0; i < 5; i++) setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* Printer page */
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* Enable printer */
    for (i = 0; i < 4; i++) setup_ui_handle_key(&ui, SETUP_KEY_DOWN); /* Output Mode */
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* -> RAW TCP (9100) */
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);  /* Printer IP */
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    for (i = 0; i < 16; i++) setup_ui_handle_key(&ui, SETUP_KEY_BACKSPACE);
    type_str(&ui, "10.25.50.200");
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);  /* Printer Port */
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);  /* LPR Queue */
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    for (i = 0; i < 8; i++) setup_ui_handle_key(&ui, SETUP_KEY_BACKSPACE);
    type_str(&ui, "rawq");
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    setup_ui_sync_to_ptcf(&ui, &cfg);
    if (strcmp(cfg.profiles[1].devname, "WIDE02") != 0 ||
        PTCF_PROF_132_GET(&cfg, 1) != 1u ||
        cfg.profiles[4].enabled != 1u ||
        cfg.profiles[4].print_mode != 1u ||
        cfg.profiles[4].print_port != 9100u ||
        cfg.profiles[4].print_ip[3] != 200u ||
        strcmp(cfg.profiles[4].print_queue, "rawq") != 0) {
        fprintf(stderr, "FAIL: multi-session/printer PTCF sync mismatch\n");
        fails++;
    }

    /* Main Menu: V cycles video modes 0 -> 1 -> 2 -> 3 -> 0 */
    setup_ui_handle_key(&ui, SETUP_KEY_ESC);
    setup_ui_handle_key(&ui, SETUP_KEY_VIDEO_CYCLE);
    setup_ui_render(&ui, cells);
    if (ui.video_mode != 1u || !find_text(cells, 19, "720x400@70")) {
        fprintf(stderr, "FAIL: video mode cycle to 720x400@70 failed\n");
        fails++;
    }
    setup_ui_handle_key(&ui, SETUP_KEY_VIDEO_CYCLE);
    setup_ui_render(&ui, cells);
    if (ui.video_mode != 2u || !find_text(cells, 19, "1280x960@60")) {
        fprintf(stderr, "FAIL: video mode cycle to 1280x960@60 failed\n");
        fails++;
    }
    setup_ui_handle_key(&ui, SETUP_KEY_VIDEO_CYCLE);
    setup_ui_render(&ui, cells);
    if (ui.video_mode != 3u || !find_text(cells, 19, "640x480@60")) {
        fprintf(stderr, "FAIL: video mode cycle to 640x480@60 failed\n");
        fails++;
    }
    setup_ui_handle_key(&ui, SETUP_KEY_VIDEO_CYCLE);
    setup_ui_render(&ui, cells);
    if (ui.video_mode != 0u || !find_text(cells, 19, "1440x800@60")) {
        fprintf(stderr, "FAIL: video mode cycle wrap to 1440x800@60 failed\n");
        fails++;
    }

    /* Display page item 6: select video mode and verify PTCF serialization preserves palette */
    for (i = 0; i < 3; i++) setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* Display page */
    for (i = 0; i < 6; i++) setup_ui_handle_key(&ui, SETUP_KEY_DOWN); /* Video Mode */
    setup_ui_handle_key(&ui, SETUP_KEY_LEFT); /* 0 -> 3 (640x480@60) */
    setup_ui_render(&ui, cells);
    if (ui.video_mode != 3u || !find_text(cells, 18, "640x480@60")) {
        fprintf(stderr, "FAIL: display page video mode edit failed\n");
        fails++;
    }
    {
        uint8_t buf[sizeof(ptcf_config_t)];
        ptcf_config_t cfg_rt;
        setup_ui_t ui_rt;
        setup_ui_sync_to_ptcf(&ui, &cfg);
        if (ptcf_serialize(&cfg, buf, sizeof(buf)) != sizeof(buf) ||
            ptcf_deserialize(&cfg_rt, buf, sizeof(buf)) != 0) {
            fprintf(stderr, "FAIL: PTCF serialize/deserialize failed for video mode\n");
            fails++;
        } else {
            setup_ui_init(&ui_rt);
            setup_ui_sync_from_ptcf(&ui_rt, &cfg_rt);
            if (ui_rt.video_mode != 3u || ui_rt.palette != ui.palette) {
                fprintf(stderr, "FAIL: video mode/palette PTCF round-trip mismatch (%u/%u vs %u/%u)\n",
                        ui_rt.video_mode, ui_rt.palette, ui.video_mode, ui.palette);
                fails++;
            }
        }
    }

    printf("Pano5250 M2 Setup UI test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
