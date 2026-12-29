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

int main(void)
{
    setup_ui_t ui;
    uint16_t cells[SETUP_ROWS * SETUP_COLS];
    int fails = 0;

    setup_ui_init(&ui);
    setup_ui_render(&ui, cells);

    if (!find_text(cells, 1, "PANO5250 SETUP MODE")) {
        fprintf(stderr, "FAIL: missing setup title\n");
        fails++;
    }
    if (!find_text(cells, 24, "SETUP")) {
        fprintf(stderr, "FAIL: missing OIA status\n");
        fails++;
    }

    /* Navigate to Display page (item 3) */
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
    setup_ui_render(&ui, cells);
    if (!find_text(cells, 6, "GREEN P39") || !find_text(cells, 8, "ON")) {
        fprintf(stderr, "FAIL: display edits did not render\n");
        fails++;
    }

    /* Navigate back and into SNA/DLSw page */
    setup_ui_handle_key(&ui, SETUP_KEY_ESC);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_DOWN);
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER);
    if (ui.page != SETUP_PAGE_SNA_DLSW) {
        fprintf(stderr, "FAIL: expected SNA/DLSw page\n");
        fails++;
    }
    setup_ui_handle_key(&ui, SETUP_KEY_ENTER); /* toggle PU 2.1 -> PU 2.0 */
    setup_ui_handle_key(&ui, SETUP_KEY_F10_SAVE);
    setup_ui_render(&ui, cells);
    if (!find_text(cells, 6, "PU 2.0") || !ui.save_req) {
        fprintf(stderr, "FAIL: SNA toggle or save flag\n");
        fails++;
    }

    printf("Pano5250 M2 Setup UI test: %s (%d fail)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
