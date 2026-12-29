/* SPDX-License-Identifier: MIT */
/* Pano5250 — SBCS EBCDIC codepage conversion API */

#ifndef PANO5250_EBCDIC_H
#define PANO5250_EBCDIC_H

#include <stdint.h>

typedef enum {
    CP_037  = 0, /* US / Canada */
    CP_1140 = 1, /* US / Canada with Euro */
    CP_500  = 2, /* International Latin-1 */
    CP_285  = 3, /* United Kingdom */
    CP_273  = 4, /* Germany / Austria */
    CP_297  = 5, /* France */
    CP_1148 = 6, /* International Latin-1 with Euro */
    CP_COUNT = 7
} pano5250_cp_t;

/* Font ROM indices matching tools/gen_font_rom.py */
#define GLYPH_POUND    0xC0u
#define GLYPH_EURO     0xC1u
#define GLYPH_CENT     0xC2u
#define GLYPH_NOT      0xC3u
#define GLYPH_SECT     0xC4u
#define GLYPH_AUML     0xC5u
#define GLYPH_OUML     0xC6u
#define GLYPH_UUML     0xC7u
#define GLYPH_SZ       0xC8u
#define GLYPH_EACUTE   0xC9u
#define GLYPH_EGRAVE   0xCAu
#define GLYPH_CCED     0xCBu
#define GLYPH_NTILDE   0xCCu
#define GLYPH_AGRAVE   0xCDu

uint8_t pano5250_ebcdic_to_glyph(pano5250_cp_t cp, uint8_t ebcdic);
uint8_t pano5250_glyph_to_ebcdic(pano5250_cp_t cp, uint8_t glyph);
uint16_t pano5250_cp_ccsid(pano5250_cp_t cp);
const char *pano5250_cp_name(pano5250_cp_t cp);

#endif /* PANO5250_EBCDIC_H */
