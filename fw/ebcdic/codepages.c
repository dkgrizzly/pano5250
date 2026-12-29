/* SPDX-License-Identifier: MIT */
/* Pano5250 — Clean-room SBCS EBCDIC codepages (CP037/1140/500/285/273/297/1148) */

#include "pano5250_ebcdic.h"

/* Base CP037 invariant & US mappings to Pano5250 font ROM glyph index */
static uint8_t base_cp037_to_glyph(uint8_t e)
{
    if (e == 0x40u) return ' ';
    /* Lowercase a-i, j-r, s-z */
    if (e >= 0x81u && e <= 0x89u) return (uint8_t)('a' + (e - 0x81u));
    if (e >= 0x91u && e <= 0x99u) return (uint8_t)('j' + (e - 0x91u));
    if (e >= 0xA2u && e <= 0xA9u) return (uint8_t)('s' + (e - 0xA2u));
    /* Uppercase A-I, J-R, S-Z */
    if (e >= 0xC1u && e <= 0xC9u) return (uint8_t)('A' + (e - 0xC1u));
    if (e >= 0xD1u && e <= 0xD9u) return (uint8_t)('J' + (e - 0xD1u));
    if (e >= 0xE2u && e <= 0xE9u) return (uint8_t)('S' + (e - 0xE2u));
    /* Digits 0-9 */
    if (e >= 0xF0u && e <= 0xF9u) return (uint8_t)('0' + (e - 0xF0u));

    switch (e) {
        case 0x4Au: return GLYPH_CENT;
        case 0x4Bu: return '.';
        case 0x4Cu: return '<';
        case 0x4Du: return '(';
        case 0x4Eu: return '+';
        case 0x4Fu: return '|';
        case 0x50u: return '&';
        case 0x5Au: return '!';
        case 0x5Bu: return '$';
        case 0x5Cu: return '*';
        case 0x5Du: return ')';
        case 0x5Eu: return ';';
        case 0x5Fu: return GLYPH_NOT;
        case 0x60u: return '-';
        case 0x61u: return '/';
        case 0x6Bu: return ',';
        case 0x6Cu: return '%';
        case 0x6Du: return '_';
        case 0x6Eu: return '>';
        case 0x6Fu: return '?';
        case 0x79u: return '`';
        case 0x7Au: return ':';
        case 0x7Bu: return '#';
        case 0x7Cu: return '@';
        case 0x7Du: return '\'';
        case 0x7Eu: return '=';
        case 0x7Fu: return '"';
        case 0xA1u: return '~';
        case 0xBAu: return '[';
        case 0xBBu: return ']';
        case 0xB0u: return '^';
        case 0xB1u: return GLYPH_POUND;
        case 0xB5u: return GLYPH_SECT;
        case 0xC0u: return '{';
        case 0xD0u: return '}';
        case 0xE0u: return '\\';
        case 0x49u: return GLYPH_NTILDE;
        default:    return ' ';
    }
}

uint8_t pano5250_ebcdic_to_glyph(pano5250_cp_t cp, uint8_t e)
{
    /* Codepage-specific national/Euro deltas over CP037 */
    switch (cp) {
        case CP_1140:
            if (e == 0x9Fu) return GLYPH_EURO;
            break;
        case CP_500:
            if (e == 0x4Au) return '[';
            if (e == 0x4Fu) return '!';
            if (e == 0x5Au) return ']';
            if (e == 0xBAu) return GLYPH_NOT;
            if (e == 0xBBu) return '|';
            if (e == 0xB0u) return GLYPH_CENT;
            break;
        case CP_1148:
            if (e == 0x9Fu) return GLYPH_EURO;
            if (e == 0x4Au) return '[';
            if (e == 0x4Fu) return '!';
            if (e == 0x5Au) return ']';
            if (e == 0xBAu) return GLYPH_NOT;
            if (e == 0xBBu) return '|';
            if (e == 0xB0u) return GLYPH_CENT;
            break;
        case CP_285: /* UK */
            if (e == 0x5Bu) return GLYPH_POUND;
            if (e == 0xB1u) return '$';
            break;
        case CP_273: /* Germany */
            if (e == 0x4Au) return GLYPH_AUML;
            if (e == 0x6Au) return GLYPH_OUML;
            if (e == 0xD0u) return GLYPH_UUML;
            if (e == 0x59u) return GLYPH_SZ;
            if (e == 0x7Cu) return GLYPH_SECT;
            if (e == 0xB5u) return '@';
            break;
        case CP_297: /* France */
            if (e == 0x4Au) return GLYPH_AGRAVE;
            if (e == 0x7Cu) return GLYPH_EGRAVE;
            if (e == 0xC0u) return GLYPH_EACUTE;
            if (e == 0xD0u) return GLYPH_CCED;
            if (e == 0x5Bu) return '$';
            if (e == 0xB1u) return GLYPH_POUND;
            break;
        case CP_037:
        default:
            break;
    }
    return base_cp037_to_glyph(e);
}

uint8_t pano5250_glyph_to_ebcdic(pano5250_cp_t cp, uint8_t glyph)
{
    uint16_t e;
    if (glyph == ' ') return 0x40u;
    for (e = 0x41u; e <= 0xFEu; e++) {
        if (pano5250_ebcdic_to_glyph(cp, (uint8_t)e) == glyph) {
            return (uint8_t)e;
        }
    }
    return 0x40u;
}

uint16_t pano5250_cp_ccsid(pano5250_cp_t cp)
{
    static const uint16_t ccsids[CP_COUNT] = { 37, 1140, 500, 285, 273, 297, 1148 };
    return (cp < CP_COUNT) ? ccsids[cp] : 37u;
}

const char *pano5250_cp_name(pano5250_cp_t cp)
{
    static const char *const names[CP_COUNT] = {
        "CP037", "CP1140", "CP500", "CP285", "CP273", "CP297", "CP1148"
    };
    return (cp < CP_COUNT) ? names[cp] : "CP037";
}
