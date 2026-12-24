#include <stdlib.h>

#include "check.h"
#include "../src/text.h"
#include "../src/widgets.h"

#define W 60
#define H 16
#define INK RGB(240, 240, 240)
#define PAPER RGB(10, 20, 40)

static const Theme *t;

static void fresh(void)
{
    t = theme_get(0);
    scr_set_ascii(0);
    scr_init(W, H, DEPTH_TRUE);
    scr_clear(PAPER);
}

/* Row y as text without trailing blanks. */
static const char *row(int y)
{
    static char line[W * 4 + 1];
    size_t n = 0;
    int x;
    for (x = 0; x < W; x++)
        n += (size_t)utf8_encode(scr_at(x, y)->ch, line + n);
    while (n && line[n - 1] == ' ')
        n--;
    line[n] = '\0';
    return line;
}

static int count_glyph(uint32_t ch)
{
    int x, y, n = 0;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            n += scr_at(x, y)->ch == ch;
    return n;
}

/* ---- layout ------------------------------------------------------------ */

static void rectangles(void)
{
    Rect r = {3, 2, 4, 1}, none = {3, 2, 0, 0}, c;
    fresh();
    CHECK(rect_has(r, 3, 2) && rect_has(r, 6, 2));
    CHECK(!rect_has(r, 7, 2) && !rect_has(r, 3, 3) && !rect_has(r, 2, 2));
    CHECK(!rect_has(none, 3, 2));
    c = rect_center(20, 6);
    CHECK(c.x == 20 && c.y == 5 && c.w == 20 && c.h == 6);
    c = rect_center(500, 500); /* too large: keep the top left visible */
    CHECK(c.x == 0 && c.y == 0);
}

static void fit_cuts_with_an_ellipsis(void)
{
    fresh();
    ui_fit(0, 0, 5, INK, PAPER, 0, "hello");
    CHECK_STR(row(0), "hello");
    ui_fit(0, 1, 4, INK, PAPER, 0, "hello");
    CHECK_STR(row(1), "hel\xE2\x80\xA6");
    ui_fit(0, 2, 1, INK, PAPER, 0, "hello");
    CHECK_STR(row(2), "\xE2\x80\xA6");
    ui_fit(0, 3, 0, INK, PAPER, 0, "hello");
    ui_fit(0, 3, -7, INK, PAPER, 0, "hello");
    ui_fit(0, 3, 9, INK, PAPER, 0, "");
    CHECK_STR(row(3), "");
    ui_fit(0, 4, 3, INK, PAPER, 0, "\xC3\xA9\xC3\xA9\xC3\xA9");
    CHECK_STR(row(4), "\xC3\xA9\xC3\xA9\xC3\xA9"); /* 3 columns, 6 bytes */
    ui_fit(0, 5, 2, INK, PAPER, 0, "\xC3\xA9\xC3\xA9\xC3\xA9");
    CHECK_STR(row(5), "\xC3\xA9\xE2\x80\xA6");
}

static void alignment(void)
{
    Rect r = {10, 0, 11, 3};
    fresh();
    ui_center(r, 0, INK, PAPER, 0, "abc");
    CHECK_STR(row(0), "              abc");
    ui_center(r, 1, INK, PAPER, 0, "much too long for it");
    CHECK_STR(row(1), "          much too l\xE2\x80\xA6");
    ui_right(20, 2, INK, PAPER, 0, "right");
    CHECK_STR(row(2), "               right");
}

static int wrap(int w, int lines, const char *s)
{
    scr_clear(PAPER);
    return ui_wrap(0, 0, w, lines, INK, PAPER, 0, s);
}

static void wrapping(void)
{
    fresh();
    CHECK_INT(wrap(10, 5, "the quick brown fox"), 2);
    CHECK_STR(row(0), "the quick");
    CHECK_STR(row(1), "brown fox");
    CHECK_INT(wrap(9, 5, "the quick brown fox"), 2); /* exact fits */
    CHECK_STR(row(1), "brown fox");
    CHECK_INT(wrap(4, 9, "incredible"), 3); /* no space to break at */
    CHECK_STR(row(0), "incr");
    CHECK_STR(row(2), "le");
    CHECK_INT(wrap(20, 9, "one\n\ntwo"), 3);
    CHECK_STR(row(1), "");
    CHECK_STR(row(2), "two");
    CHECK_INT(wrap(10, 1, "the quick brown fox"), 1);
    CHECK_STR(row(0), "the quick\xE2\x80\xA6"); /* shows that more follows */
    CHECK_INT(wrap(10, 1, "one\ntwo"), 1);
    CHECK(strncmp(row(0), "one", 3) == 0);
    CHECK(strstr(row(0), "\xE2\x80\xA6") != NULL);
    CHECK_INT(wrap(10, 3, ""), 0);
    CHECK_INT(wrap(0, 3, "x"), 0);
    CHECK_INT(wrap(-1, 3, "x"), 0);
    CHECK_INT(wrap(10, 0, "x"), 0);
    CHECK_INT(wrap(1, 3, "\xE4\xBD\xA0"), 1); /* wider than the line */
    /* Used off-screen by callers to measure a text. */
    CHECK_INT(ui_wrap(0, -1000, 10, 6, 0, 0, 0, "the quick brown fox"), 2);
}

/* ---- drawing ----------------------------------------------------------- */

static void boxes(void)
{
    Rect r = {2, 1, 20, 5}, tiny = {0, 8, 1, 1}, flat = {30, 8, 9, 1};
    fresh();
    ui_shadow(t, r);
    CHECK_INT(scr_at(3, 2)->bg, PAPER); /* not under the box itself */
    CHECK(scr_at(22, 3)->bg != PAPER && scr_at(10, 6)->bg != PAPER);
    ui_box(t, r, "Title", t->edge);
    CHECK_INT(scr_at(2, 1)->ch, 0x256D);
    CHECK_INT(scr_at(21, 5)->ch, 0x256F);
    CHECK(strstr(row(1), " Title ") != NULL);
    ui_box(t, r, "A title that is far too long", t->edge);
    CHECK_INT(scr_at(21, 1)->ch, 0x256E);
    ui_box(t, tiny, "x", t->edge);
    ui_box(t, flat, "x", t->edge);
    CHECK_INT(scr_at(30, 8)->bg, t->panel);
    ui_box(t, r, NULL, t->edge);
    CHECK(strstr(row(1), "Title") == NULL);
}

static void bars_have_eighths(void)
{
    fresh();
    ui_bar(0, 0, 10, 0, INK, PAPER);
    CHECK_INT(scr_at(0, 0)->bg, PAPER);
    ui_bar(0, 0, 10, 100, INK, PAPER);
    CHECK_INT(scr_at(9, 0)->bg, INK);
    ui_bar(0, 0, 10, 45, INK, PAPER);
    CHECK_INT(scr_at(3, 0)->bg, INK);
    CHECK_INT(scr_at(4, 0)->ch, 0x258C); /* one half */
    CHECK_INT(scr_at(5, 0)->bg, PAPER);
    ui_bar(0, 0, 10, 999, INK, PAPER);
    ui_bar(0, 0, 10, -5, INK, PAPER);
    CHECK_INT(scr_at(0, 0)->bg, PAPER);
    CHECK_INT(scr_at(10, 0)->ch, ' ');
}

static void keys_return_their_end(void)
{
    int x;
    fresh();
    x = ui_key(t, 0, 0, "Esc", "back");
    CHECK_STR(row(0), " Esc  back");
    CHECK_INT(x, 12);
    CHECK_INT(ui_key(t, 0, 1, "R", ""), 5);
    scr_set_ascii(1);
    ui_key(t, 0, 2, "R", "roll");
    CHECK_STR(row(2), "[R] roll");
}

static void dice_show_their_pips(void)
{
    int value, mode, big;
    for (mode = 0; mode < 3; mode++)
        for (big = 0; big < 2; big++)
            for (value = 0; value <= 6; value++) {
                int n;
                fresh();
                scr_set_ascii(mode == 1);
                scr_set_depth(mode == 2 ? DEPTH_MONO : DEPTH_TRUE);
                ui_die(t, 2, 2, value, big, value % 2 ? t->die_face
                                                      : t->seat[value / 2]);
                n = count_glyph(mode == 1 ? 'O' : 0x25CF);
                if (mode == 2 && !big) /* a digit in an outline */
                    CHECK_INT(scr_at(4, 3)->ch, value ? '0' + value : ' ');
                else
                    CHECK_INT(n, value);
            }
    fresh();
    ui_die(t, 0, 0, 77, 1, COL_KEEP); /* treated as blank */
    CHECK_INT(count_glyph(0x25CF), 0);
    ui_die(t, -4, -2, 5, 1, COL_KEEP);
}

static void logo_fits_its_space(void)
{
    static const Rect spaces[] = {{0, 0, 60, 8}, {5, 2, 50, 7}, {3, 1, 44, 6},
                                  {0, 0, 30, 9}, {8, 3, 20, 2}, {0, 0, 9, 1},
                                  {0, 0, 0, 0}};
    size_t i;
    int x, y, ascii;
    for (i = 0; i < 7; i++)
        for (ascii = 0; ascii < 2; ascii++) {
            uint64_t now;
            int outside = 0, h = 0;
            fresh();
            scr_set_ascii(ascii);
            for (now = 0; now < 5000; now += 90)
                h = ui_logo(t, spaces[i], now);
            CHECK(h <= spaces[i].h);
            CHECK(h >= (spaces[i].h > 0));
            for (y = 0; y < H; y++)
                for (x = 0; x < W; x++)
                    outside += !rect_has(spaces[i], x, y) &&
                               (scr_at(x, y)->ch != ' ' ||
                                scr_at(x, y)->bg != PAPER);
            CHECK_INT(outside, 0);
        }
}

static void confetti_keeps_text_and_bounds(void)
{
    Rect r = {10, 4, 30, 8}, none = {0, 0, 0, 5};
    uint64_t now;
    int x, y, outside = 0, pieces = 0;
    fresh();
    ui_confetti(t, none, 5);
    for (now = 0; now < 60000; now += 611) {
        scr_clear(PAPER);
        scr_text(12, 7, INK, PAPER, 0, "WINNER");
        ui_confetti(t, r, now);
        CHECK(strstr(row(7), "WINNER") != NULL);
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++)
                if (scr_at(x, y)->ch != ' ') {
                    outside += !rect_has(r, x, y);
                    pieces++;
                }
    }
    CHECK_INT(outside, 0);
    CHECK(pieces > 99 * 10);
}

/* ---- text field -------------------------------------------------------- */

static void press(TextField *f, KeyType type)
{
    Key k = {KEY_NONE, 0, 0, 0};
    k.type = type;
    CHECK_INT(field_key(f, &k), 1);
}

static int type_char(TextField *f, uint32_t ch)
{
    Key k = {KEY_CHAR, 0, 0, 0};
    k.ch = ch;
    return field_key(f, &k);
}

static void field_edits_whole_characters(void)
{
    TextField f;
    field_init(&f, 32, "a\xC3\xA9z");
    CHECK_INT(f.cursor, 4);
    press(&f, KEY_LEFT);
    press(&f, KEY_LEFT);
    CHECK_INT(f.cursor, 1);
    press(&f, KEY_DELETE);
    CHECK_STR(f.buf, "az");
    CHECK_INT(type_char(&f, 0x20AC), 1);
    CHECK_STR(f.buf, "a\xE2\x82\xACz");
    CHECK_INT(f.cursor, 4);
    press(&f, KEY_BACKSPACE);
    CHECK_STR(f.buf, "az");
    press(&f, KEY_HOME);
    press(&f, KEY_BACKSPACE); /* nothing before the cursor */
    press(&f, KEY_LEFT);
    CHECK_INT(f.cursor, 0);
    CHECK_INT(type_char(&f, ' '), 1);
    CHECK_STR(f.buf, " az");
    press(&f, KEY_END);
    press(&f, KEY_RIGHT);
    press(&f, KEY_DELETE); /* nothing behind it */
    CHECK_INT(f.cursor, 3);
    CHECK_STR(f.buf, " az");
}

static void field_respects_its_capacity(void)
{
    TextField f;
    int i;
    field_init(&f, 5, "abc");
    CHECK_INT(type_char(&f, 0xE9), 1); /* two bytes do not fit */
    CHECK_STR(f.buf, "abc");
    CHECK_INT(type_char(&f, 'd'), 1);
    CHECK_INT(type_char(&f, 'e'), 1);
    CHECK_STR(f.buf, "abcd");
    field_init(&f, 4, "ab\xC3\xA9"); /* never cut through a character */
    CHECK_STR(f.buf, "ab");
    field_init(&f, 100000, NULL);
    for (i = 0; i < 300; i++)
        type_char(&f, 0x20AC);
    CHECK_INT(strlen(f.buf), 126);
    CHECK_INT(f.cursor, 126);
    field_init(&f, -1, "x");
    CHECK_INT(type_char(&f, 'x'), 1);
    CHECK_STR(f.buf, "");
}

static void field_ignores_other_keys(void)
{
    static const uint32_t bad[] = {0, 7, 27, 127, 0x9B, 0x202E, 0x1F600,
                                   0x301, 0x4F60};
    Key enter = {KEY_ENTER, 0, 0, 0};
    TextField f;
    size_t i;
    field_init(&f, 32, "ok");
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK_INT(type_char(&f, bad[i]), 0);
    CHECK_INT(field_key(&f, &enter), 0);
    CHECK_STR(f.buf, "ok");
}

static void field_scrolls_to_the_cursor(void)
{
    TextField f;
    fresh();
    field_init(&f, 64, "abcdefghijklmnop");
    field_draw(t, &f, 0, 0, 10, 1, 0);
    CHECK(strstr(row(0), "\xE2\x80\xB9") != NULL); /* more to the left */
    CHECK(strstr(row(0), "op") != NULL);
    CHECK_INT(scr_at(8, 0)->bg, t->accent); /* cursor behind the text */
    CHECK_INT(scr_at(10, 0)->ch, ' ');
    press(&f, KEY_HOME);
    field_draw(t, &f, 0, 1, 10, 1, 0);
    CHECK_INT(scr_at(1, 1)->ch, 'a');
    CHECK_INT(scr_at(1, 1)->bg, t->accent);
    CHECK_INT(scr_at(8, 1)->ch, 0x203A); /* more to the right */
    field_draw(t, &f, 0, 2, 10, 0, 0);
    CHECK(scr_at(1, 2)->bg != t->accent);
    field_draw(t, &f, 0, 3, 2, 1, 0); /* no room: draws nothing */
    CHECK_STR(row(3), "");
}

/* ---- themes ------------------------------------------------------------ */

typedef struct { double r, g, b; } Light;

static double linear(int c)
{
    double x = c / 255.0;
    return x * (x * (x * 0.305306011 + 0.682171111) + 0.012522878);
}

static Light light_of(Color c)
{
    Light l;
    l.r = linear((int)(c >> 16));
    l.g = linear((int)(c >> 8 & 255));
    l.b = linear((int)(c & 255));
    return l;
}

/* WCAG contrast ratio times 10. */
static int contrast(Color a, Color b)
{
    Light p = light_of(a), q = light_of(b);
    double x = 0.2126 * p.r + 0.7152 * p.g + 0.0722 * p.b + 0.05;
    double y = 0.2126 * q.r + 0.7152 * q.g + 0.0722 * q.b + 0.05;
    return (int)((x > y ? x / y : y / x) * 10);
}

static void themes_are_readable(void)
{
    int i, s;
    CHECK(theme_count() >= 6);
    CHECK(theme_get(-1) == theme_get(0));
    CHECK(theme_get(999) == theme_get(theme_count() - 1));
    for (i = 0; i < theme_count(); i++) {
        const Theme *p = theme_get(i);
        int before = check_failed;
        CHECK(contrast(p->text, p->bg) >= 90);
        CHECK(contrast(p->text, p->panel) >= 90);
        CHECK(contrast(p->dim, p->bg) >= 45);
        CHECK(contrast(p->dim, p->panel) >= 45);
        CHECK(contrast(p->accent, p->bg) >= 45);
        CHECK(contrast(p->accent, p->panel) >= 45);
        CHECK(contrast(p->good, p->panel) >= 45);
        CHECK(contrast(p->warn, p->panel) >= 45);
        CHECK(contrast(p->bad, p->panel) >= 45);
        CHECK(contrast(p->sel_fg, p->sel_bg) >= 45);
        CHECK(contrast(p->die_pip, p->die_face) >= 45);
        /* A selected row has to show without colour as well. */
        CHECK(contrast(p->sel_bg, p->panel) >= 45);
        for (s = 0; s < LUDO_SEATS; s++)
            CHECK(contrast(p->seat_light[s], p->panel) >= 45);
        if (check_failed != before)
            printf("  in theme %s\n", p->name);
    }
}

/* How a colour looks with red-green colour blindness (Machado et al. 2009). */
static Light seen_by(Color c, int kind)
{
    static const double m[2][3][3] = {
        {{0.152286, 1.052583, -0.204868}, {0.114503, 0.786281, 0.099216},
         {-0.003882, -0.048116, 1.051998}},
        {{0.367322, 0.860646, -0.227968}, {0.280085, 0.672501, 0.047413},
         {-0.011820, 0.042940, 0.968881}}
    };
    const double (*k)[3] = m[kind];
    Light l = light_of(c), o;
    o.r = k[0][0] * l.r + k[0][1] * l.g + k[0][2] * l.b;
    o.g = k[1][0] * l.r + k[1][1] * l.g + k[1][2] * l.b;
    o.b = k[2][0] * l.r + k[2][1] * l.g + k[2][2] * l.b;
    return o;
}

static void clarity_works_for_colour_blind_players(void)
{
    const Theme *p = NULL;
    int i, a, b, kind;
    for (i = 0; i < theme_count(); i++)
        if (strcmp(theme_get(i)->name, "Clarity") == 0)
            p = theme_get(i);
    CHECK(p != NULL);
    if (!p)
        return;
    for (kind = 0; kind < 2; kind++)
        for (a = 0; a < 4; a++)
            for (b = 0; b < a; b++) {
                Light x = seen_by(p->seat[a], kind);
                Light y = seen_by(p->seat[b], kind);
                double dr = x.r - y.r, dg = x.g - y.g, db = x.b - y.b;
                CHECK(dr * dr + dg * dg + db * db > 0.12);
            }
}

int main(void)
{
    RUN(rectangles);
    RUN(fit_cuts_with_an_ellipsis);
    RUN(alignment);
    RUN(wrapping);
    RUN(boxes);
    RUN(bars_have_eighths);
    RUN(keys_return_their_end);
    RUN(dice_show_their_pips);
    RUN(logo_fits_its_space);
    RUN(confetti_keeps_text_and_bounds);
    RUN(field_edits_whole_characters);
    RUN(field_respects_its_capacity);
    RUN(field_ignores_other_keys);
    RUN(field_scrolls_to_the_cursor);
    RUN(themes_are_readable);
    RUN(clarity_works_for_colour_blind_players);
    scr_free();
    return CHECK_REPORT("widgets");
}
