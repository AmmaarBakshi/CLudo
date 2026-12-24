/* The screen layer is tested through the real term_write(): standard output is
 * redirected to a file and the bytes are replayed on a tiny terminal model. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdlib.h>
#ifdef _WIN32
#include <io.h>
#define dup _dup
#define dup2 _dup2
#define close _close
#define fileno _fileno
#else
#include <unistd.h>
#endif

#include "check.h"
#include "../src/screen.h"
#include "../src/text.h"

#define W 40
#define H 12

#define INK RGB(240, 240, 240)
#define PAPER RGB(10, 20, 40)

static char out[1 << 20]; /* what the last present() sent */
static size_t out_len;

static void present(void)
{
    FILE *tmp = tmpfile();
    int saved;

    out_len = 0;
    out[0] = '\0';
    CHECK(tmp != NULL);
    if (!tmp)
        return;
    fflush(stdout);
    saved = dup(1);
    dup2(fileno(tmp), 1);
    scr_present();
    dup2(saved, 1);
    close(saved);
    rewind(tmp);
    out_len = fread(out, 1, sizeof out - 1, tmp);
    out[out_len] = '\0';
    fclose(tmp);
}

/* ---- terminal model ---------------------------------------------------- */

static Cell seen[H][W];
static int cur_x, cur_y, misuse; /* misuse: anything a terminal might scroll,
                                    wrap or not understand */

static Color palette_arg(const int *p, int n, int i)
{
    if (i + 4 < n && p[i + 1] == 2)
        return RGB(p[i + 2], p[i + 3], p[i + 4]);
    misuse++;
    return 0;
}

static void model_sgr(const int *p, int n, Cell *pen)
{
    int i;
    for (i = 0; i < n; i++) {
        switch (p[i]) {
        case 0: pen->attr = 0; pen->fg = pen->bg = 0; break;
        case 1: pen->attr |= ATTR_BOLD; break;
        case 2: pen->attr |= ATTR_DIM; break;
        case 4: pen->attr |= ATTR_UNDER; break;
        case 38: pen->fg = palette_arg(p, n, i); i += 4; break;
        case 48: pen->bg = palette_arg(p, n, i); i += 4; break;
        default: misuse++;
        }
    }
}

static void model_run(const char *s)
{
    static Cell pen;
    while (*s) {
        if (*s == '\x1b') {
            int p[32] = {0}, n = 0, private_mode;
            s += 2; /* ESC [ */
            private_mode = *s == '?';
            s += private_mode;
            for (;; s++) {
                if (*s >= '0' && *s <= '9')
                    p[n] = p[n] * 10 + (*s - '0');
                else if (*s == ';')
                    n++;
                else
                    break;
            }
            n++;
            if (*s == 'H') {
                cur_y = p[0] - 1;
                cur_x = p[1] - 1;
            } else if (*s == 'C') {
                cur_x += p[0] ? p[0] : 1;
            } else if (*s == 'm') {
                model_sgr(p, n, &pen);
            } else if (*s == 'J') {
                memset(seen, 0, sizeof seen);
            } else if (!private_mode) {
                misuse++;
            }
            s++;
        } else {
            uint32_t ch = utf8_next(&s);
            if (ch < 32 || cur_x < 0 || cur_x >= W || cur_y < 0 ||
                cur_y >= H) {
                misuse++;
                return;
            }
            seen[cur_y][cur_x] = pen;
            seen[cur_y][cur_x].ch = ch;
            cur_x++;
        }
    }
}

static int model_differences(void)
{
    int x, y, n = 0;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            const Cell *want = scr_at(x, y), *got = &seen[y][x];
            int blank = want->ch == ' ' && !(want->attr & ATTR_UNDER);
            n += want->ch != got->ch || want->bg != got->bg ||
                 (!blank && (want->fg != got->fg || want->attr != got->attr));
        }
    return n;
}

/* ---- tests ------------------------------------------------------------- */

static void fresh(ColorDepth depth)
{
    scr_set_ascii(0);
    scr_init(W, H, depth);
    scr_clear(PAPER);
}

static void drawing_respects_grid_and_clip(void)
{
    fresh(DEPTH_TRUE);
    scr_put(-1, 0, 'x', INK, PAPER, 0);
    scr_put(0, -1, 'x', INK, PAPER, 0);
    scr_put(W, 0, 'x', INK, PAPER, 0);
    scr_put(0, H, 'x', INK, PAPER, 0);
    CHECK(scr_at(-1, 0) == NULL && scr_at(0, H) == NULL);
    scr_fill(-5, -5, 1000000000, 2147483647, RGB(1, 2, 3));
    CHECK_INT(scr_at(0, 0)->bg, RGB(1, 2, 3));
    CHECK_INT(scr_at(W - 1, H - 1)->bg, RGB(1, 2, 3));

    scr_clear(PAPER);
    scr_clip(5, 2, 10, 4);
    scr_clip(0, 0, 8, 100); /* only x 5..7, y 2..5 remain */
    scr_fill(0, 0, W, H, INK);
    CHECK_INT(scr_at(5, 2)->bg, INK);
    CHECK_INT(scr_at(7, 5)->bg, INK);
    CHECK_INT(scr_at(8, 2)->bg, PAPER);
    CHECK_INT(scr_at(4, 2)->bg, PAPER);
    CHECK_INT(scr_at(5, 6)->bg, PAPER);
    scr_clip(20, 0, 5, 5); /* no overlap: nothing can be drawn */
    scr_fill(0, 0, W, H, RGB(9, 9, 9));
    CHECK_INT(scr_at(21, 1)->bg, PAPER);
    scr_unclip();
    scr_put(0, 0, 'k', INK, COL_KEEP, 0);
    scr_put(0, 0, 'k', COL_KEEP, RGB(7, 7, 7), 0);
    CHECK_INT(scr_at(0, 0)->fg, INK);
    CHECK_INT(scr_at(0, 0)->bg, RGB(7, 7, 7));
}

static void text_is_utf8_and_safe(void)
{
    char *dump;
    fresh(DEPTH_TRUE);
    CHECK_INT(scr_text(1, 0, INK, PAPER, 0, "Ren\xC3\xA9"), 4);
    CHECK_INT(scr_at(4, 0)->ch, 0xE9);
    /* Columns count even where nothing is visible. */
    CHECK_INT(scr_text(W - 2, 0, INK, PAPER, 0, "abcdef"), 6);
    CHECK_INT(scr_at(W - 1, 0)->ch, 'b');
    /* A wide character keeps the width that text_width() promised. */
    CHECK_INT(scr_text(0, 1, INK, PAPER, 0, "\xE4\xBD\xA0!"), 3);
    CHECK_INT(scr_at(0, 1)->ch, '?');
    CHECK_INT(scr_at(2, 1)->ch, '!');
    /* Escapes, newlines and broken UTF-8 never reach the terminal. */
    scr_text(0, 2, INK, PAPER, 0, "\x1b[2J\n\r\x07\x9B\xFF\xC3");
    scr_put(0, 3, 0x9B, INK, PAPER, 0);
    scr_put(1, 3, 0xD800, INK, PAPER, 0);
    scr_put(2, 3, 0x7FFFFFFF, INK, PAPER, 0);
    scr_put(3, 3, 0x301, INK, PAPER, 0);
    CHECK_INT(scr_at(0, 3)->ch, ' ');
    CHECK_INT(scr_at(2, 3)->ch, '?');
    CHECK_INT(scr_textf(0, 4, INK, PAPER, 0, "%d%%", 42), 3);
    dump = scr_dump(0);
    CHECK(dump != NULL);
    if (dump) {
        const char *p = dump;
        uint32_t ch;
        int bad = 0, lines = 0;
        while ((ch = utf8_next(&p)) != 0) {
            lines += ch == '\n';
            bad += (ch < 32 && ch != '\n') || (ch >= 0x7F && ch < 0xA0);
        }
        CHECK_INT(bad, 0);
        CHECK_INT(lines, H);
    }
    free(dump);
}

static void ascii_mode_has_only_ascii(void)
{
    static const uint32_t glyphs[] = {
        0x2500, 0x2502, 0x256D, 0x2570, 0x2550, 0x2551, 0x2554, 0x2580,
        0x2584, 0x2588, 0x258C, 0x2590, 0x258E, 0x2589, 0x2591, 0x25CF,
        0x25CB, 0x25C6, 0x2605, 0x25BA, 0x25C4, 0x25B2, 0x25BC, 0x25B6,
        0x2026, 0xD7, 0xB7, 0xB2, 0x2074, 0x2190, 0x2191, 0x2192, 0x2193,
        0x2713, 0xE9, 0xDC, 0x20AC, 0x3B1
    };
    size_t i;
    fresh(DEPTH_TRUE);
    scr_set_ascii(1);
    for (i = 0; i < sizeof glyphs / sizeof glyphs[0]; i++) {
        scr_put(0, 0, glyphs[i], INK, PAPER, 0);
        CHECK(scr_at(0, 0)->ch > 32 && scr_at(0, 0)->ch < 127);
    }
    scr_text(0, 0, INK, PAPER, 0, "\xE2\x95\xAD\xE2\x94\x80\xE2\x94\x82"
                                  "\xE2\x98\x85\xC3\xA9\xC2\xB3\xE2\x80\xA6");
    CHECK_INT(scr_at(0, 0)->ch, '+');
    CHECK_INT(scr_at(1, 0)->ch, '-');
    CHECK_INT(scr_at(2, 0)->ch, '|');
    CHECK_INT(scr_at(3, 0)->ch, '*');
    CHECK_INT(scr_at(4, 0)->ch, 'e');
    CHECK_INT(scr_at(5, 0)->ch, '3');
    CHECK_INT(scr_at(6, 0)->ch, '.');
    scr_set_ascii(0);
}

static void only_changes_are_sent(void)
{
    fresh(DEPTH_TRUE);
    scr_text(3, 3, INK, PAPER, 0, "hello");
    present();
    CHECK(strstr(out, "hello") != NULL);
    CHECK(strncmp(out, "\x1b[?2026h", 8) == 0);
    CHECK(strcmp(out + out_len - 8, "\x1b[?2026l") == 0);
    present();
    CHECK_INT(out_len, 0);

    /* Redrawing the same frame costs nothing either. */
    scr_clear(PAPER);
    scr_text(3, 3, INK, PAPER, 0, "hello");
    present();
    CHECK_INT(out_len, 0);

    /* The text colour of a blank is invisible. */
    scr_put(20, 5, ' ', RGB(255, 0, 0), PAPER, 0);
    present();
    CHECK_INT(out_len, 0);

    scr_put(4, 3, 'E', INK, PAPER, 0);
    present();
    CHECK(strstr(out, "E") != NULL && strstr(out, "l") == strrchr(out, 'l'));
    CHECK(out_len > 0 && out_len < 80);

    scr_invalidate();
    present();
    CHECK(strstr(out, "hEllo") != NULL);
}

static unsigned seed = 12345;

static int random_below(int n)
{
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 16) % (unsigned)n);
}

/* Whatever is drawn, the terminal must end up showing exactly the grid. */
static void terminal_matches_grid(void)
{
    static const uint32_t glyphs[] = {' ', 'a', 0x2580, 0x25CF, 0xE9, ' '};
    static const Color colors[] = {PAPER, INK, RGB(255, 0, 0), RGB(0, 90, 0)};
    int frame, i, wrong = 0, newlines = 0;

    fresh(DEPTH_TRUE);
    misuse = 0;
    for (frame = 0; frame < 200; frame++) {
        for (i = random_below(30); i > 0; i--)
            scr_put(random_below(W), random_below(H),
                    glyphs[random_below(6)], colors[random_below(4)],
                    colors[random_below(4)], (uint8_t)random_below(8));
        if (frame % 50 == 49)
            scr_invalidate();
        /* Keep the corner busy: it must never scroll the terminal. */
        scr_put(W - 1, H - 1, (uint32_t)('a' + frame % 26), INK, PAPER, 0);
        present();
        newlines += strchr(out, '\n') != NULL || strchr(out, '\r') != NULL;
        model_run(out);
        wrong += model_differences();
    }
    CHECK_INT(wrong, 0);
    CHECK_INT(misuse, 0);
    CHECK_INT(newlines, 0);
}

/* The SGR sequence sent for a single letter in the given colours. */
static const char *style_for(Color fg, Color bg)
{
    static char style[128];
    char *end;
    const char *p;
    scr_clear(bg == RGB(1, 1, 1) ? 0 : RGB(1, 1, 1));
    present();
    scr_put(0, 0, 'Q', fg, bg, 0);
    present();
    p = strstr(out, "H");
    CHECK(p != NULL);
    if (!p)
        return "";
    text_copy(style, sizeof style, p + 1);
    end = strchr(style, 'Q');
    if (end)
        *end = '\0';
    return style;
}

static void colours_are_reduced(void)
{
    fresh(DEPTH_TRUE);
    CHECK_STR(style_for(RGB(1, 2, 3), RGB(4, 5, 6)),
              "\x1b[38;2;1;2;3;48;2;4;5;6m");
    scr_set_depth(DEPTH_256);
    CHECK_STR(style_for(RGB(255, 0, 0), RGB(0, 0, 95)),
              "\x1b[38;5;196;48;5;17m");
    CHECK_STR(style_for(RGB(238, 238, 238), RGB(8, 8, 8)),
              "\x1b[38;5;255;48;5;232m");
    scr_set_depth(DEPTH_16);
    /* Dark colours keep their hue, greyish ones stay grey. */
    CHECK_STR(style_for(RGB(255, 82, 99), RGB(23, 99, 63)), "\x1b[91;42m");
    CHECK_STR(style_for(RGB(144, 155, 192), RGB(11, 16, 32)),
              "\x1b[37;40m");
    /* Two different colours must not hide the text. */
    CHECK_STR(style_for(RGB(30, 34, 40), RGB(11, 16, 32)), "\x1b[37;40m");
    scr_set_depth(DEPTH_MONO);
    CHECK_STR(style_for(INK, PAPER), "");
    scr_clear(PAPER);
    scr_put(0, 0, 'Q', PAPER, INK, ATTR_BOLD);
    scr_put(1, 0, 0x2580, INK, INK, 0);
    scr_put(2, 0, 0x2580, PAPER, INK, 0);
    present();
    CHECK(strstr(out, "\x1b[1;7mQ") != NULL); /* reverse stands for bg */
    CHECK(strstr(out, "\xE2\x96\x88\xE2\x96\x84") != NULL);
    CHECK(strstr(out, "38;") == NULL && strstr(out, "48;") == NULL);
}

static void any_size_is_survivable(void)
{
    static const int sizes[][2] = {{0, 0}, {-3, 5}, {5, 0}, {1, 1}, {200, 3},
                                   {2, 90}, {W, H}};
    size_t i;
    fresh(DEPTH_TRUE);
    scr_clip(30, 10, 5, 2);
    for (i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        char *dump;
        CHECK_INT(scr_resize(sizes[i][0], sizes[i][1]), 0);
        scr_clear(PAPER);
        scr_fill(0, 0, 500, 500, INK);
        scr_text(0, 0, INK, PAPER, 0, "resize");
        scr_dim_all(50);
        present();
        CHECK(out_len > 0); /* always a full repaint */
        dump = scr_dump(1);
        CHECK(dump != NULL);
        free(dump);
    }
    CHECK_INT(scr_at(W - 1, H - 1)->bg, col_mix(INK, 0, 50)); /* clip reset */
    scr_free();
    CHECK_INT(scr_width(), 0);
    scr_put(0, 0, 'x', INK, PAPER, 0);
    scr_present();
    fresh(DEPTH_TRUE);
}

static void dump_is_true_colour(void)
{
    char *dump;
    fresh(DEPTH_16);
    scr_put(0, 0, 'Z', RGB(1, 2, 3), RGB(4, 5, 6), 0);
    dump = scr_dump(1);
    CHECK(dump && strncmp(dump, "\x1b[38;2;1;2;3;48;2;4;5;6mZ", 25) == 0);
    free(dump);
}

static void colour_helpers(void)
{
    CHECK_INT(col_mix(RGB(10, 20, 30), RGB(200, 100, 0), 0), RGB(10, 20, 30));
    CHECK_INT(col_mix(RGB(10, 20, 30), RGB(200, 100, 0), 100),
              RGB(200, 100, 0));
    CHECK_INT(col_mix(0, RGB(255, 255, 255), 50), RGB(128, 128, 128));
    CHECK_INT(col_mix(0, RGB(255, 255, 255), 900), RGB(255, 255, 255));
    CHECK_INT(col_on(RGB(255, 230, 80)), RGB(0, 0, 0));
    CHECK_INT(col_on(RGB(20, 40, 120)), RGB(255, 255, 255));
}

int main(void)
{
    RUN(drawing_respects_grid_and_clip);
    RUN(text_is_utf8_and_safe);
    RUN(ascii_mode_has_only_ascii);
    RUN(only_changes_are_sent);
    RUN(terminal_matches_grid);
    RUN(colours_are_reduced);
    RUN(any_size_is_survivable);
    RUN(dump_is_true_colour);
    RUN(colour_helpers);
    scr_free();
    return CHECK_REPORT("screen");
}
