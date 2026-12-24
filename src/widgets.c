/* widgets.c - boxes, text layout, logo, dice, confetti and text input.
 *
 * The logo and the dice are small anti-aliased pictures. Each terminal cell
 * holds two "pixels" stacked with the upper half block, which are close to
 * square in common fonts. */
#include <string.h>

#include "text.h"
#include "widgets.h"

/* Provided by screen.c: what the terminal can show. */
ColorDepth scr_depth(void);
int scr_ascii(void);

#define WHITE RGB(255, 255, 255)
#define BLACK RGB(0, 0, 0)

/* ---- rectangles and boxes ---------------------------------------------- */

int rect_has(Rect r, int x, int y)
{
    return x >= r.x && y >= r.y && x - r.x < r.w && y - r.y < r.h;
}

Rect rect_center(int w, int h)
{
    Rect r;
    r.x = (scr_width() - w) / 2;
    r.y = (scr_height() - h) / 2;
    if (r.x < 0) r.x = 0;
    if (r.y < 0) r.y = 0;
    r.w = w;
    r.h = h;
    return r;
}

void ui_box(const Theme *t, Rect r, const char *title, Color edge)
{
    int i, x1 = r.x + r.w - 1, y1 = r.y + r.h - 1;

    scr_fill(r.x, r.y, r.w, r.h, t->panel);
    if (r.w < 2 || r.h < 2)
        return;
    for (i = r.x + 1; i < x1; i++) {
        scr_put(i, r.y, 0x2500, edge, t->panel, 0);
        scr_put(i, y1, 0x2500, edge, t->panel, 0);
    }
    for (i = r.y + 1; i < y1; i++) {
        scr_put(r.x, i, 0x2502, edge, t->panel, 0);
        scr_put(x1, i, 0x2502, edge, t->panel, 0);
    }
    scr_put(r.x, r.y, 0x256D, edge, t->panel, 0);
    scr_put(x1, r.y, 0x256E, edge, t->panel, 0);
    scr_put(r.x, y1, 0x2570, edge, t->panel, 0);
    scr_put(x1, y1, 0x256F, edge, t->panel, 0);
    if (title && *title && r.w >= 8) {
        int w = text_width(title), room = r.w - 6;
        if (w > room)
            w = room;
        scr_put(r.x + 2, r.y, ' ', edge, t->panel, 0);
        ui_fit(r.x + 3, r.y, w, t->accent, t->panel, ATTR_BOLD, title);
        scr_put(r.x + 3 + w, r.y, ' ', edge, t->panel, 0);
    }
}

static void shade(const Theme *t, int x, int y, int percent)
{
    const Cell *c = scr_at(x, y);
    if (c)
        scr_put(x, y, c->ch, col_mix(c->fg, t->shadow, percent),
                col_mix(c->bg, t->shadow, percent), c->attr);
}

/* Two columns to the right and one row below, fading at the outer edge. */
void ui_shadow(const Theme *t, Rect r)
{
    int i;
    for (i = 1; i < r.h; i++) {
        shade(t, r.x + r.w, r.y + i, 65);
        shade(t, r.x + r.w + 1, r.y + i, 35);
    }
    for (i = 2; i < r.w + 2; i++)
        shade(t, r.x + i, r.y + r.h, i < r.w ? 65 : i == r.w ? 50 : 25);
    shade(t, r.x + 1, r.y + r.h, 35);
}

void ui_rule(const Theme *t, int x, int y, int w)
{
    int i;
    for (i = 0; i < w; i++)
        scr_put(x + i, y, 0x2500, t->edge, COL_KEEP, 0);
}

/* ---- text layout ------------------------------------------------------- */

void ui_fit(int x, int y, int w, Color fg, Color bg, uint8_t attr,
            const char *s)
{
    int whole = text_width(s) <= w, used = 0;
    uint32_t cp;

    if (w <= 0)
        return;
    while ((cp = utf8_next(&s)) != 0) {
        int cw = cp_width(cp);
        if (used + cw > (whole ? w : w - 1))
            break;
        if (cw > 0)
            scr_put(x + used, y, cp, fg, bg, attr);
        if (cw > 1)
            scr_put(x + used + 1, y, ' ', fg, bg, attr);
        used += cw;
    }
    if (!whole)
        scr_put(x + used, y, 0x2026, fg, bg, attr);
}

void ui_center(Rect r, int y, Color fg, Color bg, uint8_t attr, const char *s)
{
    int w = text_width(s);
    if (w >= r.w)
        ui_fit(r.x, y, r.w, fg, bg, attr, s);
    else
        scr_text(r.x + (r.w - w) / 2, y, fg, bg, attr, s);
}

void ui_right(int right_x, int y, Color fg, Color bg, uint8_t attr,
              const char *s)
{
    scr_text(right_x - text_width(s), y, fg, bg, attr, s);
}

/* Length in bytes of the longest prefix of s that fits into w columns, broken
 * at a space if possible. *next is where the following line starts. */
static size_t line_break(const char *s, int w, const char **next)
{
    const char *p = s, *space = NULL;
    int used = 0;

    for (;;) {
        const char *here = p;
        uint32_t cp = utf8_next(&p);
        if (cp == 0) {
            *next = here;
            return (size_t)(here - s);
        }
        if (cp == '\n') {
            *next = p;
            return (size_t)(here - s);
        }
        if (cp == ' ')
            space = here;
        used += cp_width(cp);
        if (used > w) {
            if (space && space > s)
                here = space;
            else if (here == s)
                here = p; /* wider than the line: always make progress */
            *next = here;
            while (**next == ' ')
                ++*next;
            return (size_t)(here - s);
        }
    }
}

int ui_wrap(int x, int y, int w, int max_lines, Color fg, Color bg,
            uint8_t attr, const char *s)
{
    int lines = 0;

    if (w <= 0)
        return 0;
    while (*s && lines < max_lines) {
        const char *next, *p = s;
        size_t len = line_break(s, w, &next);
        int col = x;
        /* The last line we may use shows that there was more. */
        if (lines == max_lines - 1 && *next) {
            char tail[512];
            size_t i;
            text_copy(tail, sizeof tail, s);
            for (i = 0; tail[i]; i++)
                if (tail[i] == '\n')
                    tail[i] = ' ';
            if (text_width(tail) <= w) /* cut by a newline, not by width */
                text_copy(tail + strlen(tail), sizeof tail - strlen(tail),
                          "          ");
            ui_fit(x, y + lines, w, fg, bg, attr, tail);
            return lines + 1;
        }
        while (p < s + len) {
            uint32_t cp = utf8_next(&p);
            if (cp_width(cp) > 0)
                scr_put(col, y + lines, cp, fg, bg, attr);
            col += cp_width(cp);
        }
        s = next;
        lines++;
    }
    return lines;
}

/* ---- pixels ------------------------------------------------------------ */

static void put_pixels(int x, int y, Color top, Color bottom)
{
    if (top == bottom)
        scr_put(x, y, ' ', top, top, 0);
    else
        scr_put(x, y, 0x2580, top, bottom, 0);
}

static Color under(int x, int y)
{
    const Cell *c = scr_at(x, y);
    return c ? c->bg : BLACK;
}

/* Is the point inside a rounded rectangle at 0,0? */
static int in_round_rect(double x, double y, double w, double h, double r)
{
    double dx, dy;
    if (x < 0 || y < 0 || x > w || y > h)
        return 0;
    dx = x < r ? r - x : x > w - r ? x - (w - r) : 0;
    dy = y < r ? r - y : y > h - r ? y - (h - r) : 0;
    return dx * dx + dy * dy <= r * r;
}

/* Blending edges needs in-between colours, so with 16 or fewer the coverage
 * is rounded to all or nothing. */
static int soften(int coverage)
{
    if (scr_depth() <= DEPTH_16)
        return coverage >= 50 ? 100 : 0;
    return coverage;
}

/* -1..1 over one turn: a parabola pair, visually the same as a sine. */
static double wave(double turn)
{
    turn -= (double)(long long)turn;
    if (turn < 0)
        turn += 1;
    return turn < 0.5 ? 16 * turn * (0.5 - turn)
                      : -16 * (turn - 0.5) * (1 - turn);
}

/* ---- logo -------------------------------------------------------------- */

#define STROKE 0.27 /* of the letter height */

static const double letter_width[5] = {0.82, 0.70, 0.84, 0.86, 0.90};

/* The letters C L U D O as shapes of height 1. */
static int in_letter(int letter, double x, double y)
{
    double w = letter_width[letter], s = STROKE;
    int hole = in_round_rect(x - s, y - s, w - 2 * s, 1 - 2 * s, 0.10);

    switch (letter) {
    case 0:
        return in_round_rect(x, y, w, 1, 0.32) && !hole &&
               !(x > w / 2 && y > 0.36 && y < 0.64);
    case 1:
        return in_round_rect(x, y, w, 1, 0.06) && (x < s || y > 1 - s);
    case 2:
        /* A tall round rect whose top lies above the letter. */
        return y >= 0 && in_round_rect(x, y + 1, w, 2, 0.32) &&
               !in_round_rect(x - s, y + 1, w - 2 * s, 2 - s, 0.12);
    case 3:
        return (in_round_rect(x, y, w, 1, 0.36) ||
                in_round_rect(x, y, w / 2, 1, 0.06)) && !hole;
    default:
        return in_round_rect(x, y, w, 1, 0.36) && !hole;
    }
}

/* Percentage of the pixel at px,py covered by a letter h pixels tall. */
static int letter_coverage(int letter, double px, double py, double h)
{
    int i, j, hits = 0;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++)
            hits += in_letter(letter, (px + (i + 0.5) / 4) / h,
                              (py + (j + 0.5) / 4) / h);
    return hits * 100 / 16;
}

static Color letter_color(const Theme *t, int letter, double x, double y)
{
    /* The O carries all four colours, laid out like the yards. */
    if (letter == 4)
        letter = y < 0.5 ? (x < letter_width[4] / 2 ? 0 : 1)
                         : (x < letter_width[4] / 2 ? 3 : 2);
    return t->seat[letter];
}

/* Runs over the letters from left to right and then rests for a while. */
static double shine_position(uint64_t now_ms, double width)
{
    return (double)(now_ms % 4200) / 1600.0 * (width + 24) - 12;
}

static void logo_letter(const Theme *t, int letter, int x0, double left, int y0,
                        int rows, double h, double shine)
{
    double w = letter_width[letter] * h, mid = left + w / 2, d = shine - mid;
    double hop = d > -7 && d < 7 ? 1.4 * (1 - d * d / 49) : 0;
    int col, row, half;

    for (row = 0; row < rows; row++) {
        for (col = (int)left; col <= (int)(left + w + 1); col++) {
            Color px[2];
            for (half = 0; half < 2; half++) {
                double lx = col - left, ly = row * 2 + half - 2 + hop;
                Color bg = under(x0 + col, y0 + row), c;
                double glint = shine - col - ly * 0.6;
                int shadow = soften(letter_coverage(letter, lx - 1,
                                                    ly - 1 - hop, h));
                int cover = soften(letter_coverage(letter, lx, ly, h));

                c = letter_color(t, letter, (lx + 0.5) / h, (ly + 0.5) / h);
                c = ly < h / 2 ? col_mix(c, WHITE, (int)(34 - 68 * ly / h))
                               : col_mix(c, BLACK, (int)(44 * ly / h - 22));
                if (glint > -3 && glint < 3)
                    c = col_mix(c, WHITE,
                                (int)(75 * (glint < 0 ? 3 + glint
                                                      : 3 - glint) / 3));
                bg = col_mix(bg, t->shadow, shadow * 70 / 100);
                px[half] = col_mix(bg, c, cover);
            }
            if (px[0] != px[1] || px[0] != under(x0 + col, y0 + row))
                put_pixels(x0 + col, y0 + row, px[0], px[1]);
        }
    }
}

/* Block letters out of '#' for terminals without block glyphs. */
static void logo_letter_ascii(const Theme *t, int letter, int x0, double left,
                              int y0, double h)
{
    int col, row;
    double w = letter_width[letter] * h;
    for (row = 0; row < (int)h / 2; row++)
        for (col = (int)left; col < (int)(left + w + 0.5); col++) {
            double x = (col - left + 0.5) / h, y = (row + 0.5) * 2 / h;
            if (in_letter(letter, x, y))
                scr_put(x0 + col, y0 + row, '#',
                        letter_color(t, letter, x, y), COL_KEEP, ATTR_BOLD);
        }
}

static int logo_line(const Theme *t, Rect r)
{
    static const char name[] = "CLUDO";
    int i, x = r.x + (r.w - 9) / 2;

    if (r.h < 1)
        return 0;
    if (r.w >= 17)
        for (i = 0; i < 4; i++)
            scr_put(i < 2 ? x - 4 + 2 * i : x + 6 + 2 * i, r.y, 0x25CF,
                    t->seat[i], COL_KEEP, 0);
    for (i = 0; i < 5; i++)
        scr_put(x + 2 * i, r.y, (uint32_t)name[i],
                i < 4 ? t->seat_light[i] : t->accent, COL_KEEP, ATTR_BOLD);
    return 1;
}

int ui_logo(const Theme *t, Rect r, uint64_t now_ms)
{
    double total = 0, left, h = 12, gap;
    int i, rows, x0;

    for (i = 0; i < 5; i++)
        total += letter_width[i];
    /* One row above the letters is for the hop, the shadow needs half a row
     * below them. */
    while (h >= 8 && (h * total + h * 0.2 * 4 > r.w - 2 || h / 2 + 2 > r.h))
        h -= 2;
    if (h < 8)
        return logo_line(t, r);
    gap = h * 0.2;
    total = total * h + gap * 4;
    x0 = r.x + (r.w - (int)total) / 2;
    rows = (int)h / 2 + 2;
    left = 0;
    for (i = 0; i < 5; i++) {
        if (scr_ascii())
            logo_letter_ascii(t, i, x0, left, r.y + 1, h);
        else
            logo_letter(t, i, x0, left, r.y, rows, h,
                        shine_position(now_ms, total));
        left = (double)(int)(left + letter_width[i] * h + gap + 0.5);
    }
    return rows;
}

/* ---- bar and keys ------------------------------------------------------ */

void ui_bar(int x, int y, int w, int percent, Color fg, Color bg)
{
    int i, eighths;
    int plain = scr_ascii() || scr_depth() == DEPTH_MONO;

    percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    eighths = (w * 8 * percent + 50) / 100;
    for (i = 0; i < w; i++) {
        int part = eighths - i * 8;
        if (plain)
            scr_put(x + i, y, part >= 4 ? 0x2588 : 0xB7, fg, COL_KEEP, 0);
        else if (part >= 8)
            scr_put(x + i, y, ' ', fg, fg, 0);
        else if (part <= 0)
            scr_put(x + i, y, ' ', bg, bg, 0);
        else /* U+258F is one eighth, U+2589 is seven */
            scr_put(x + i, y, 0x2590u - (uint32_t)part, fg, bg, 0);
    }
}

int ui_key(const Theme *t, int x, int y, const char *key, const char *label)
{
    int plain = scr_ascii() || scr_depth() == DEPTH_MONO;
    Color cap = plain ? COL_KEEP : col_mix(t->panel, t->text, 22);

    scr_put(x++, y, plain ? '[' : ' ', t->text, cap, 0);
    x += scr_text(x, y, t->text, cap, ATTR_BOLD, key);
    scr_put(x++, y, plain ? ']' : ' ', t->text, cap, 0);
    if (label && *label)
        x += 1 + scr_text(x + 1, y, t->dim, COL_KEEP, 0, label);
    return x + 2;
}

/* ---- dice -------------------------------------------------------------- */

/* Bit row * 3 + column for each pip of the values 0..6. */
static const uint16_t pips[7] = {0x000, 0x010, 0x044, 0x054, 0x145, 0x155,
                                 0x16D};

static void die_body(const Theme *t, int x, int y, int w, int h, Color face)
{
    int col, row, half, i, j;
    /* The thickness is shown below the face, so the die looks solid. A thin
     * line all around keeps a white die visible on a white panel. */
    double depth = h > 3 ? 1.0 : 0, radius = h > 3 ? 2.2 : 1.4;
    double line = 0.3, top = h > 3 ? line : 0;
    Color side = face == t->die_face ? t->die_edge
                                     : col_mix(face, BLACK, 38);

    for (row = 0; row < h; row++)
        for (col = 0; col < w; col++) {
            Color px[2];
            for (half = 0; half < 2; half++) {
                int outer = 0, inner = 0;
                for (j = 0; j < 4; j++)
                    for (i = 0; i < 4; i++) {
                        double u = col + (i + 0.5) / 4;
                        double v = row * 2 + half + (j + 0.5) / 4;
                        outer += in_round_rect(u, v, w, h * 2, radius);
                        inner += in_round_rect(u - line, v - top,
                                               w - 2 * line,
                                               h * 2 - depth - top, radius);
                    }
                px[half] = col_mix(under(x + col, y + row), side,
                                   soften(outer * 100 / 16));
                px[half] = col_mix(px[half], face, soften(inner * 100 / 16));
            }
            put_pixels(x + col, y + row, px[0], px[1]);
        }
}

/* Outlined version for terminals without colour. */
static void die_outline(const Theme *t, int x, int y, int w, int h, int value)
{
    int i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            int side = i == 0 || i == w - 1, flat = j == 0 || j == h - 1;
            uint32_t ch = side && flat ? (j ? (i ? 0x256F : 0x2570)
                                            : (i ? 0x256E : 0x256D))
                        : side ? 0x2502 : flat ? 0x2500 : ' ';
            scr_put(x + i, y + j, ch, t->text, t->bg, 0);
        }
    if (h == 3 && value) /* no room for pips inside the outline */
        scr_put(x + 2, y + 1, (uint32_t)('0' + value), t->text, t->bg,
                ATTR_BOLD);
}

void ui_die(const Theme *t, int x, int y, int value, int big, Color face)
{
    int w = big ? 9 : 5, h = big ? 5 : 3, mono = scr_depth() == DEPTH_MONO;
    int step = big ? 2 : 1, top = big ? 1 : 0, i;
    Color body = face == COL_KEEP ? t->die_face : face;
    /* Leaning towards white pips, the usual look of a coloured die. */
    Color pip = body == t->die_face ? t->die_pip
                                    : col_on(col_mix(body, BLACK, 20));

    if (value < 0 || value > 6)
        value = 0;
    if (mono) {
        die_outline(t, x, y, w, h, value);
        if (!big)
            return;
        pip = t->text;
    } else if (scr_ascii()) {
        scr_fill(x, y, w, h, body);
    } else {
        die_body(t, x, y, w, h, body);
    }
    for (i = 0; i < 9; i++)
        if (pips[value] >> i & 1)
            scr_put(x + (big ? 2 : 1) + i % 3 * step, y + top + i / 3, 0x25CF,
                    pip, COL_KEEP, 0);
}

/* ---- confetti ---------------------------------------------------------- */

static uint32_t scramble(uint32_t x)
{
    x = (x ^ (x >> 16)) * 0x45D9F3Bu;
    x = (x ^ (x >> 16)) * 0x45D9F3Bu;
    return x ^ (x >> 16);
}

/* Every piece follows a fixed path computed from the time alone, so nothing
 * has to be stored between frames. Pieces pass behind text. */
void ui_confetti(const Theme *t, Rect r, uint64_t now_ms)
{
    static const uint16_t shapes[] = {0, 0, 0, 0x25CF, 0x25AA, 0x25A0};
    int i, count = r.w * r.h / 22;

    if (r.w <= 0 || r.h <= 0)
        return;
    for (i = 0; i < count; i++) {
        uint32_t h = scramble((uint32_t)i + 1);
        int fall = r.h * 2 + 8; /* in half rows, starting above the area */
        double seconds = (double)now_ms / 1000.0;
        double speed = 7 + (double)(h >> 8 & 15);
        double drop = seconds * speed + (double)(h >> 12 & 1023);
        double turn = seconds * 0.35 + (double)(h >> 4 & 63) / 64;
        int y = (int)((long long)drop % fall) - 4;
        int x = (int)((h >> 3) % (uint32_t)r.w) + (int)(wave(turn) * 2.5);
        uint32_t shape = shapes[h % 6];
        Color c = h % 5 == 4 ? t->accent : t->seat[h % 5];
        const Cell *cell;

        /* Tumbling: the piece catches the light now and then. */
        c = col_mix(c, WHITE, (int)(15 + 15 * wave(turn * 3)));
        cell = scr_at(r.x + x, r.y + y / 2);
        if (y < 0 || !rect_has(r, r.x + x, r.y + y / 2) || !cell ||
            cell->ch != ' ')
            continue;
        if (!shape)
            shape = y % 2 ? 0x2584 : 0x2580;
        scr_put(r.x + x, r.y + y / 2, shape, c, COL_KEEP, 0);
    }
}

/* ---- text field -------------------------------------------------------- */

static int char_before(const TextField *f, int at)
{
    do
        at--;
    while (at > 0 && ((unsigned char)f->buf[at] & 0xC0) == 0x80);
    return at < 0 ? 0 : at;
}

static int char_after(const TextField *f, int at)
{
    const char *p = f->buf + at;
    utf8_next(&p);
    return (int)(p - f->buf);
}

static void field_erase(TextField *f, int from, int to)
{
    memmove(f->buf + from, f->buf + to, strlen(f->buf + to) + 1);
    f->cursor = from;
}

/* Returns 0 for something that is not a printable, one-column character. */
static int field_insert(TextField *f, uint32_t ch)
{
    char typed[5] = {0}, clean[5];
    int len = utf8_encode(ch, typed), used = (int)strlen(f->buf);

    if (ch != ' ' && !text_clean(clean, sizeof clean, typed))
        return 0;
    if (used + len < f->cap) {
        memmove(f->buf + f->cursor + len, f->buf + f->cursor,
                (size_t)(used - f->cursor) + 1);
        memcpy(f->buf + f->cursor, typed, (size_t)len);
        f->cursor += len;
    }
    return 1; /* also when full, so that typing never triggers shortcuts */
}

void field_init(TextField *f, int cap, const char *initial)
{
    memset(f, 0, sizeof *f);
    f->cap = cap < 1 ? 1 : cap > (int)sizeof f->buf ? (int)sizeof f->buf : cap;
    f->cursor = (int)text_clean(f->buf, (size_t)f->cap,
                                initial ? initial : "");
}

int field_key(TextField *f, const Key *k)
{
    switch (k->type) {
    case KEY_CHAR:
        return field_insert(f, k->ch);
    case KEY_BACKSPACE:
        field_erase(f, char_before(f, f->cursor), f->cursor);
        return 1;
    case KEY_DELETE:
        field_erase(f, f->cursor, char_after(f, f->cursor));
        return 1;
    case KEY_LEFT:
        f->cursor = char_before(f, f->cursor);
        return 1;
    case KEY_RIGHT:
        f->cursor = char_after(f, f->cursor);
        return 1;
    case KEY_HOME:
        f->cursor = 0;
        return 1;
    case KEY_END:
        f->cursor = (int)strlen(f->buf);
        return 1;
    default:
        return 0;
    }
}

void field_draw(const Theme *t, const TextField *f, int x, int y, int w,
                int focused, uint64_t now_ms)
{
    /* Without colour the underline is all that marks the field. */
    uint8_t attr = scr_depth() == DEPTH_MONO ? ATTR_UNDER : 0;
    Color bg = col_mix(t->panel, t->text, focused ? 16 : 8);
    const char *p = f->buf;
    int col = 0, cursor_col = 0, room = w - 2, first, i;

    if (w < 3)
        return;
    while (p < f->buf + f->cursor) {
        utf8_next(&p);
        cursor_col++;
    }
    /* The cursor needs a column of its own behind the text. */
    first = cursor_col >= room ? cursor_col - room + 1 : 0;
    scr_put(x, y, 0x258E, focused ? t->accent : t->edge, bg, 0);
    for (i = 1; i < w; i++)
        scr_put(x + i, y, ' ', t->text, bg, attr);
    for (p = f->buf; *p; col++) {
        uint32_t cp = utf8_next(&p);
        if (col >= first && col < first + room)
            scr_put(x + 1 + col - first, y, cp, t->text, bg, attr);
    }
    if (first > 0)
        scr_put(x + 1, y, 0x2039, t->dim, bg, attr);
    if (col > first + room)
        scr_put(x + w - 2, y, 0x203A, t->dim, bg, attr);
    if (focused && now_ms % 1060 < 640) {
        const Cell *c = scr_at(x + 1 + cursor_col - first, y);
        if (c)
            scr_put(x + 1 + cursor_col - first, y, c->ch, col_on(t->accent),
                    t->accent, 0);
    }
}
