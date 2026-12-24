/* theme.c - the palettes.
 *
 * seat[] is what tokens are painted with, so each one has to stand out from
 * cell_a, cell_b and its own seat_dark[]. seat_light[] is used for writing on
 * panels; light themes therefore put a deeper shade there, and a pale tint in
 * seat_dark[]. tests/test_widgets.c checks the contrast of every pair that
 * carries text. */
#include "theme.h"

static const Theme themes[] = {
    {   /* Deep blue night with warm gold. */
        .name = "Midnight",
        .bg = 0x0B1020,
        .panel = 0x161D33, .edge = 0x46558A, .shadow = 0x03050B,
        .text = 0xE8ECF8, .dim = 0x909BC0, .accent = 0xFFC857,
        .sel_bg = 0x7C96FF, .sel_fg = 0x0B1020,
        .good = 0x5FE3A1, .warn = 0xFFB454, .bad = 0xFF7584,
        .cell_a = 0x303B60, .cell_b = 0x273152,
        .board = 0x121930, .star = 0xDDE4FF,
        .die_face = 0xF6F3EA, .die_pip = 0x1B2138, .die_edge = 0xBDB7A6,
        .seat = {0xFF5263, 0x3DDC84, 0xFFC93C, 0x4DA3FF},
        .seat_dark = {0x7A213B, 0x17633F, 0x8A6210, 0x204D92},
        .seat_light = {0xFF9AA5, 0x9CF2C1, 0xFFE38F, 0xA3CFFF},
    },
    {   /* Warm paper and clean primary colours. */
        .name = "Daylight",
        .bg = 0xF3F0E8,
        .panel = 0xFFFFFF, .edge = 0xBDB5A2, .shadow = 0xB9B2A2,
        .text = 0x23283A, .dim = 0x636980, .accent = 0x2F50C8,
        .sel_bg = 0x2F50C8, .sel_fg = 0xFFFFFF,
        .good = 0x1A7A48, .warn = 0x8F5B00, .bad = 0xC4283A,
        .cell_a = 0xFFFFFF, .cell_b = 0xF1EDE3,
        .board = 0xD6CFBD, .star = 0xC07F00,
        .die_face = 0xFFFFFF, .die_pip = 0x23283A, .die_edge = 0xA9A18E,
        .seat = {0xE5384A, 0x1FA463, 0xF2B200, 0x2F6FED},
        .seat_dark = {0xF8BCC3, 0xAFE3C7, 0xFCE5A2, 0xBAD2FC},
        .seat_light = {0xB81F33, 0x0F7044, 0x856000, 0x1D4FBF},
    },
    {   /* Arcade tubes on violet black. */
        .name = "Neon",
        .bg = 0x08040F,
        .panel = 0x170B2A, .edge = 0x8B3DFF, .shadow = 0x000000,
        .text = 0xF4EBFF, .dim = 0xA890CC, .accent = 0x00F5D4,
        .sel_bg = 0xFF4FA3, .sel_fg = 0x14001F,
        .good = 0x39FF88, .warn = 0xFFE45E, .bad = 0xFF5C7A,
        .cell_a = 0x2C1450, .cell_b = 0x210E3E,
        .board = 0x10071E, .star = 0x00F5D4,
        .die_face = 0x2A1150, .die_pip = 0x00F5D4, .die_edge = 0xFF4FA3,
        .seat = {0xFF2D6F, 0x39FF6A, 0xFFF23D, 0x22C7FF},
        .seat_dark = {0x6B0F3A, 0x0F5C34, 0x666010, 0x0B4A78},
        .seat_light = {0xFF8CB0, 0xA6FFBE, 0xFFF9A3, 0x9BE8FF},
    },
    {   /* A varnished board with maple squares and painted pieces. */
        .name = "Walnut",
        .bg = 0x2A1B12,
        .panel = 0x3B281B, .edge = 0x9A6E48, .shadow = 0x120A05,
        .text = 0xF7E9D2, .dim = 0xC2A683, .accent = 0xF2B45A,
        .sel_bg = 0xE8A850, .sel_fg = 0x2A1B12,
        .good = 0xA5D274, .warn = 0xF2B45A, .bad = 0xF79480,
        .cell_a = 0xEBD0A2, .cell_b = 0xDEBE8A,
        .board = 0x54351F, .star = 0x8E4A12,
        .die_face = 0xFBF1DD, .die_pip = 0x4A2A16, .die_edge = 0xC4A372,
        .seat = {0xD23A2E, 0x3E9450, 0xF4B41A, 0x2F74C0},
        .seat_dark = {0x7E231B, 0x23572F, 0x8F6410, 0x1B426F},
        .seat_light = {0xFFA898, 0xA9D99A, 0xFFD873, 0x9CC8F5},
    },
    {   /* Seats differ in lightness and along blue-yellow, so they stay apart
           with red-green colour blindness. */
        .name = "Clarity",
        .bg = 0x0E1116,
        .panel = 0x1A1F28, .edge = 0x5A677B, .shadow = 0x000000,
        .text = 0xF5F7FA, .dim = 0xA3AEBD, .accent = 0xFFFFFF,
        .sel_bg = 0xF5F7FA, .sel_fg = 0x0E1116,
        .good = 0x7FD8FF, .warn = 0xFFE066, .bad = 0xFF9A66,
        .cell_a = 0x38414F, .cell_b = 0x2E3642,
        .board = 0x151A21, .star = 0xFFFFFF,
        .die_face = 0xFFFFFF, .die_pip = 0x0E1116, .die_edge = 0xA3AEBD,
        .seat = {0xD5480F, 0x7FE0D0, 0xFFE94A, 0x3F6BFF},
        .seat_dark = {0x5C2008, 0x2B5F58, 0x6B6118, 0x1B2F75},
        .seat_light = {0xFFA077, 0xB9F2E8, 0xFFF3A0, 0xA9BEFF},
    },
    {   /* Blue screen, sixteen colours, 1989. */
        .name = "Retro",
        .bg = 0x000084,
        .panel = 0x0000A8, .edge = 0x55FFFF, .shadow = 0x000030,
        .text = 0xFFFFFF, .dim = 0xA8B4F0, .accent = 0xFFFF55,
        .sel_bg = 0x55FFFF, .sel_fg = 0x000060,
        .good = 0x55FF55, .warn = 0xFFFF55, .bad = 0xFF9090,
        .cell_a = 0xB4B4B4, .cell_b = 0xA0A0A0,
        .board = 0x000060, .star = 0x000084,
        .die_face = 0xFFFFFF, .die_pip = 0x0000A8, .die_edge = 0xA8A8A8,
        .seat = {0xFF4848, 0x3CF03C, 0xFFFF55, 0x3C64FF},
        .seat_dark = {0x8C0000, 0x006C00, 0x8C6400, 0x0000A8},
        .seat_light = {0xFFA0A0, 0x90FF90, 0xFFFFA0, 0xA0C4FF},
    },
    {   /* Cool slate and frost, low glare for long games. */
        .name = "Arctic",
        .bg = 0x242A36,
        .panel = 0x2F3746, .edge = 0x66758F, .shadow = 0x141820,
        .text = 0xECEFF4, .dim = 0xAAB5C8, .accent = 0x8FD3E8,
        .sel_bg = 0x8FD3E8, .sel_fg = 0x1C222C,
        .good = 0xA9D18E, .warn = 0xEDCB87, .bad = 0xF0969E,
        .cell_a = 0xD5DCE8, .cell_b = 0xC4CDDC,
        .board = 0x3C465A, .star = 0x4C5F80,
        .die_face = 0xECEFF4, .die_pip = 0x2E3440, .die_edge = 0xA3AEC2,
        .seat = {0xD1495B, 0x4F9D69, 0xEDAE2F, 0x3F7CC4},
        .seat_dark = {0x7A2F3E, 0x2F5F41, 0x8A661E, 0x27497A},
        .seat_light = {0xF4A9B2, 0xB3DBA6, 0xF5D79A, 0xA6CBF2},
    },
    {   /* Blossom pinks on soft white. */
        .name = "Sakura",
        .bg = 0xFCEEF2,
        .panel = 0xFFFAFB, .edge = 0xE0A3B6, .shadow = 0xD9B3C0,
        .text = 0x3A2430, .dim = 0x7D5F6C, .accent = 0xB02A5E,
        .sel_bg = 0xB02A5E, .sel_fg = 0xFFFFFF,
        .good = 0x2B7A55, .warn = 0x8F5A10, .bad = 0xB8283C,
        .cell_a = 0xFFFFFF, .cell_b = 0xFBE9EE,
        .board = 0xEBC4D0, .star = 0xB02A5E,
        .die_face = 0xFFFFFF, .die_pip = 0xB02A5E, .die_edge = 0xD48FA6,
        .seat = {0xE0395F, 0x3AA878, 0xF0A92B, 0x5B78E0},
        .seat_dark = {0xF9B8C8, 0xB5E3CF, 0xFBE0AC, 0xC5D0F8},
        .seat_light = {0xB01F45, 0x1C7350, 0x875700, 0x3552BD},
    },
};

int theme_count(void)
{
    return (int)(sizeof themes / sizeof themes[0]);
}

const Theme *theme_get(int index)
{
    int last = theme_count() - 1;
    return &themes[index < 0 ? 0 : index > last ? last : index];
}
