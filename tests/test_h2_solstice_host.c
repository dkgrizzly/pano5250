/* SPDX-License-Identifier: MIT */
/* Pano5250 — Phase H2 host interoperability test against Solstice System/38 */

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "pano5250_ds5250.h"
#include "pano5250_ebcdic.h"
#include "pano5250_tn5250.h"

static int sock_tx(void *ctx, const uint8_t *data, uint16_t len)
{
    int fd = *(int *)ctx;
    uint16_t sent = 0u;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, (size_t)(len - sent), 0);
        if (n <= 0) {
            perror("send");
            return -1;
        }
        sent = (uint16_t)(sent + n);
    }
    return 0;
}

static void dump_screen(const ds5250_t *ds)
{
    uint8_t r, c;
    int nonspace = 0;
    printf("+");
    for (c = 0; c < ds->cols; c++) putchar('-');
    printf("+\n");
    for (r = 0; r < ds->rows; r++) {
        putchar('|');
        for (c = 0; c < ds->cols; c++) {
            uint8_t ch = pano5250_ebcdic_to_glyph(ds->codepage,
                                                  ds->ebcdic[r * ds->cols + c]);
            if (ch < 0x20u || ch > 0x7Eu) ch = '.';
            if (ch != ' ') nonspace++;
            putchar((char)ch);
        }
        printf("|\n");
    }
    printf("+");
    for (c = 0; c < ds->cols; c++) putchar('-');
    printf("+\n");
    printf("nonspace=%d fields=%u cursor=(%u,%u) msg_wait=%u err=%u\n",
           nonspace, ds->field_count, ds->cur_row, ds->cur_col,
           ds->msg_wait, ds->err_active);
}

int main(int argc, char **argv)
{
    const char *host = (argc > 1) ? argv[1] : "127.0.0.1";
    int port = (argc > 2) ? atoi(argv[2]) : 2333;
    int wait_loops = (argc > 3) ? atoi(argv[3]) : 20;
    int fd;
    struct sockaddr_in sa;
    ds5250_t ds;
    tn5250_client_t tn;
    uint8_t buf[2048];
    int i;
    size_t total_rx = 0u;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return 1;
    }

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &sa.sin_addr) != 1) {
        fprintf(stderr, "Bad IP: %s\n", host);
        close(fd);
        return 1;
    }

    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        perror("connect");
        close(fd);
        return 1;
    }

    ds5250_init(&ds, DS_MODEL_3179_2, CP_037);
    tn5250_init(&tn, &ds, NULL, "CON00", "IBM-3179-2", 37u, sock_tx, &fd);

    for (i = 0; i < wait_loops; i++) {
        fd_set rfds;
        struct timeval tv;
        int rc;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        tv.tv_sec = 0;
        tv.tv_usec = 500000;
        rc = select(fd + 1, &rfds, NULL, NULL, &tv);
        if (rc > 0 && FD_ISSET(fd, &rfds)) {
            ssize_t n = recv(fd, buf, sizeof(buf), 0);
            if (n <= 0) {
                fprintf(stderr, "Connection closed (n=%zd, errno=%d)\n", n, errno);
                break;
            }
            total_rx += (size_t)n;
            tn5250_rx(&tn, buf, (uint16_t)n);
            if (tn.records_rx >= 1u && i >= 4) break;
        }
    }

    printf("Connected to %s:%d | total_rx=%zu | eor=%u | gds_rx=%u | gds_tx=%u\n",
           host, port, total_rx, tn.eor_enabled, tn.records_rx, tn.records_tx);
    dump_screen(&ds);
    close(fd);
    return (tn.eor_enabled && tn.records_rx >= 1u) ? 0 : 2;
}
