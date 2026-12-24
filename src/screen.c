/* screen.c - cell grid, colour reduction and minimal terminal updates.
 *
 * Two grids are kept: `back` is what the program draws into, in full colour;
 * `front` is what the terminal shows, already reduced to its colour depth.
 * Comparing after the reduction means that a colour animation which is
 * invisible at 256 colours costs no output at all. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "screen.h"
#include "text.h"

/* A cell as the terminal sees it. fg and bg are palette indexes, or RGB at
 * DEPTH_TRUE. ANY means "does not show", so it never causes output. */
typedef struct {
    uint32_t ch, fg, bg, attr;
} Shown;

#define ANY 0xFFFFFFFFu
#define ATTR_REVERSE 8u /* only used at DEPTH_MONO */

static Cell *back;
static Shown *front;
static int grid_w, grid_h;
static int clip_x0, clip_y0, clip_x1, clip_y1; /* x1, y1 exclusive */
static ColorDepth depth = DEPTH_TRUE;
static int ascii_only;
static int repaint = 1;
static Color base_bg; /* last scr_clear colour: "paper" at DEPTH_MONO */

/* ---- colours ----------------------------------------------------------- */

static int red(Color c) { return (int)(c >> 16) & 255; }
static int green(Color c) { return (int)(c >> 8) & 255; }
static int blue(Color c) { return (int)c & 255; }

static int luma(Color c)
{
    return (red(c) * 54 + green(c) * 183 + blue(c) * 19) >> 8;
}

Color col_mix(Color a, Color b, int percent)
{
    int p = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    int q = 100 - p;
    return RGB((red(a) * q + red(b) * p + 50) / 100,
               (green(a) * q + green(b) * p + 50) / 100,
               (blue(a) * q + blue(b) * p + 50) / 100);
}

/* sRGB channel to linear light. A cubic fit is close enough here and needs no
 * libm, which would be an extra link flag on Unix. */
static double linear(int channel)
{
    double c = channel / 255.0;
    return c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878);
}

Color col_on(Color bg)
{
    double y = 0.2126 * linear(red(bg)) + 0.7152 * linear(green(bg)) +
               0.0722 * linear(blue(bg));
    /* WCAG contrast with white is 1.05/(y+.05), with black (y+.05)/.05. */
    return (y + 0.05) * (y + 0.05) > 1.05 * 0.05 ? RGB(0, 0, 0)
                                                 : RGB(255, 255, 255);
}

typedef struct { double l, a, b; } Lab;

static double cube_root(double x)
{
    double y = 0.3 + 0.7 * x;
    int i;
    for (i = 0; i < 12; i++)
        y = (2.0 * y + x / (y * y)) / 3.0;
    return y;
}

/* OKLab: distances in it match what the eye calls "a similar colour". */
static Lab to_lab(Color c)
{
    double r = linear(red(c)), g = linear(green(c)), b = linear(blue(c));
    double l = cube_root(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    double m = cube_root(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    double s = cube_root(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    Lab o;
    o.l = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
    o.a = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
    o.b = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
    return o;
}

/* Colours 0-15 differ between terminals; these are typical values. */
static const Color ansi16[16] = {
    0x000000, 0xC01C1C, 0x1CA01C, 0xB88A00, 0x1C40C8, 0x9828A0, 0x2096B8,
    0xC8C8C8, 0x686868, 0xF05050, 0x40D840, 0xF5E560, 0x5088FF, 0xD860D0,
    0x60DCDC, 0xFFFFFF
};

static Color palette_color(int i)
{
    static const int step[6] = {0, 95, 135, 175, 215, 255};
    if (i < 16)
        return ansi16[i];
    if (i < 232) {
        i -= 16;
        return RGB(step[i / 36], step[i / 6 % 6], step[i % 6]);
    }
    i = 8 + (i - 232) * 10;
    return RGB(i, i, i);
}

static double chroma(const Lab *c)
{
    double square = c->a * c->a + c->b * c->b, root = 0.2;
    int i;
    for (i = 0; i < 6; i++) /* Newton; precise enough from 0 to 0.4 */
        root = (root + square / root) / 2;
    return root;
}

/* Closest palette entry. Palettes are so coarse that distance alone would turn
 * a dark green yard grey, so a colour that has a hue must keep one. With only
 * 16 colours a greyish one must also not gain any. */
static int nearest(Color c, int first, int last)
{
    static Lab lab[256];
    static int ready;
    Lab want = to_lab(c);
    double best = 1e9;
    int i, found = first;
    /* Would one name this colour by its hue, not "black" or "grey"? */
    int vivid = want.l > 0.27 && chroma(&want) > (last < 16 ? 0.088 : 0.07);

    if (!ready) {
        for (i = 0; i < 256; i++)
            lab[i] = to_lab(palette_color(i));
        ready = 1;
    }
    for (i = first; i <= last; i++) {
        double dl = want.l - lab[i].l, da = want.a - lab[i].a;
        double db = want.b - lab[i].b;
        double dc = chroma(&want) - chroma(&lab[i]);
        /* What is left of the distance is a change of hue: the worst kind,
         * as it makes a red yard pink. */
        double d = dl * dl + 3 * (da * da + db * db) - 2 * dc * dc;
        int neutral = chroma(&lab[i]) < 0.03;
        if (neutral ? vivid : last < 16 && !vivid)
            continue;
        if (d < best) {
            best = d;
            found = i;
        }
    }
    return found;
}

/* nearest() with a cache: a frame uses the same few colours again and again. */
static uint32_t reduce(Color c)
{
    static struct { Color c; uint32_t index; ColorDepth depth; } memo[1024];
    unsigned slot;

    if (depth == DEPTH_TRUE)
        return c;
    slot = (unsigned)((c * 2654435761u) >> 22);
    if (memo[slot].c != c || memo[slot].depth != depth) {
        memo[slot].c = c;
        memo[slot].depth = depth;
        memo[slot].index = depth == DEPTH_16
            ? (uint32_t)nearest(c, 0, 15) : (uint32_t)nearest(c, 16, 255);
    }
    return memo[slot].index;
}

/* ---- glyphs ------------------------------------------------------------ */

enum { UPPER_HALF = 0x2580, LOWER_HALF = 0x2584, FULL_BLOCK = 0x2588,
       LEFT_HALF = 0x258C, RIGHT_HALF = 0x2590 };

static uint32_t to_ascii(uint32_t ch)
{
    static const struct { uint16_t from, to; char as; } map[] = {
        {0x00B2, 0x00B3, 0},   {0x00B7, 0x00B7, '.'}, {0x00B9, 0x00B9, '1'},
        {0x00D7, 0x00D7, 'x'}, {0x2010, 0x2015, '-'}, {0x2018, 0x201B, '\''},
        {0x201C, 0x201F, '"'}, {0x2022, 0x2022, 'o'}, {0x2026, 0x2026, '.'},
        {0x2039, 0x2039, '<'}, {0x203A, 0x203A, '>'}, {0x2074, 0x2074, '4'},
        {0x2190, 0x2190, '<'}, {0x2191, 0x2191, '^'}, {0x2192, 0x2192, '>'},
        {0x2193, 0x2193, 'v'}, {0x2219, 0x2219, '.'},
        {0x2500, 0x2501, '-'}, {0x2502, 0x2503, '|'}, {0x2504, 0x2505, '-'},
        {0x2506, 0x2507, '|'}, {0x2508, 0x2509, '-'}, {0x250A, 0x250B, '|'},
        {0x254C, 0x254D, '-'}, {0x254E, 0x254F, '|'}, {0x2550, 0x2550, '='},
        {0x2551, 0x2551, '|'}, {0x2571, 0x2571, '/'}, {0x2572, 0x2572, '\\'},
        {0x2573, 0x2573, 'X'}, {0x2574, 0x2574, '-'}, {0x2575, 0x2575, '|'},
        {0x2576, 0x2576, '-'}, {0x2577, 0x2577, '|'},
        {0x2580, 0x2580, '"'}, {0x2581, 0x2583, '_'}, {0x2584, 0x2588, '#'},
        {0x2589, 0x258B, '#'}, {0x258C, 0x258C, ']'}, {0x258D, 0x258F, '|'},
        {0x2590, 0x2590, '['}, {0x2591, 0x2591, '.'}, {0x2592, 0x2592, ':'},
        {0x2593, 0x2593, '%'}, {0x2594, 0x2594, '"'}, {0x2595, 0x2595, '|'},
        {0x2596, 0x259F, '#'}, {0x25A0, 0x25A0, '#'}, {0x25A1, 0x25A1, 'o'},
        {0x25AA, 0x25AA, '*'}, {0x25AB, 0x25AB, '.'}, {0x25B2, 0x25B5, '^'},
        {0x25B6, 0x25BB, '>'}, {0x25BC, 0x25BF, 'v'}, {0x25C0, 0x25C5, '<'},
        {0x25C6, 0x25C8, '*'}, {0x25CA, 0x25CA, '*'}, {0x25CB, 0x25CC, 'o'},
        {0x25CF, 0x25CF, 'O'}, {0x25C9, 0x25C9, 'O'}, {0x25E6, 0x25E6, 'o'},
        {0x2605, 0x2606, '*'}, {0x2660, 0x2667, '*'}, {0x2713, 0x2714, '+'},
        {0x2717, 0x2718, 'x'}
    };
    /* U+00C0..U+00FF without their accents, for names and chat. */
    static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTs"
                                "aaaaaaaceeeeiiiidnooooo/ouuuuyty";
    size_t i;

    if (ch < 0x7F)
        return ch;
    for (i = 0; i < sizeof map / sizeof map[0]; i++)
        if (ch >= map[i].from && ch <= map[i].to)
            return map[i].as ? (uint32_t)map[i].as : ch - 0xB2 + '2';
    if (ch >= 0xC0 && ch <= 0xFF)
        return (uint32_t)latin[ch - 0xC0];
    if (ch > 0x2500 && ch < 0x2580) /* the remaining box pieces are corners */
        return '+';
    return '?';
}

/* Whatever ends up in the grid must advance the cursor by exactly one column,
 * or everything after it on the line would shift. */
static uint32_t one_column(uint32_t ch)
{
    if (ch < 0x20 || (ch >= 0x7F && ch < 0xA0))
        return ' ';
    if (ch > 0x10FFFF || cp_width(ch) != 1)
        ch = '?';
    return ascii_only ? to_ascii(ch) : ch;
}

/* ---- grid -------------------------------------------------------------- */

int scr_resize(int w, int h)
{
    size_t n;
    Cell *cells;
    Shown *shown;

    if (w < 0) w = 0;
    if (h < 0) h = 0;
    n = (size_t)w * (size_t)h + 1; /* +1: malloc(0) may return NULL */
    cells = malloc(n * sizeof *cells);
    shown = malloc(n * sizeof *shown);
    if (!cells || !shown) {
        free(cells);
        free(shown);
        return -1;
    }
    free(back);
    free(front);
    back = cells;
    front = shown;
    grid_w = w;
    grid_h = h;
    repaint = 1;
    scr_unclip();
    scr_clear(base_bg);
    return 0;
}

int scr_init(int w, int h, ColorDepth d)
{
    scr_set_depth(d);
    return scr_resize(w, h);
}

void scr_free(void)
{
    free(back);
    free(front);
    back = NULL;
    front = NULL;
    grid_w = grid_h = 0;
    scr_unclip();
}

void scr_set_depth(ColorDepth d)
{
    if (d != depth)
        repaint = 1;
    depth = d;
}

void scr_set_ascii(int on)
{
    if (!!on != ascii_only)
        repaint = 1;
    ascii_only = !!on;
}

ColorDepth scr_depth(void) { return depth; }
int scr_ascii(void) { return ascii_only; }

int scr_width(void) { return grid_w; }
int scr_height(void) { return grid_h; }
void scr_invalidate(void) { repaint = 1; }

void scr_clear(Color bg)
{
    size_t i, n = (size_t)grid_w * (size_t)grid_h;
    base_bg = bg;
    for (i = 0; i < n; i++) {
        back[i].ch = ' ';
        back[i].fg = back[i].bg = bg;
        back[i].attr = 0;
    }
}

void scr_unclip(void)
{
    clip_x0 = clip_y0 = 0;
    clip_x1 = grid_w;
    clip_y1 = grid_h;
}

/* x + w without overflowing for absurd widths. */
static int span_end(int x, int w)
{
    if (w <= 0)
        return x;
    return x > 0x3FFFFFFF - w ? 0x3FFFFFFF : x + w;
}

void scr_clip(int x, int y, int w, int h)
{
    int x1 = span_end(x, w), y1 = span_end(y, h);
    if (x > clip_x0) clip_x0 = x;
    if (y > clip_y0) clip_y0 = y;
    if (x1 < clip_x1) clip_x1 = x1;
    if (y1 < clip_y1) clip_y1 = y1;
}

void scr_put(int x, int y, uint32_t ch, Color fg, Color bg, uint8_t attr)
{
    Cell *c;
    if (x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1)
        return;
    c = &back[(size_t)y * (size_t)grid_w + (size_t)x];
    c->ch = one_column(ch);
    if (fg != COL_KEEP) c->fg = fg & 0xFFFFFF;
    if (bg != COL_KEEP) c->bg = bg & 0xFFFFFF;
    c->attr = attr;
}

void scr_fill(int x, int y, int w, int h, Color bg)
{
    int x0 = x > clip_x0 ? x : clip_x0, x1 = span_end(x, w), i, j;
    int y0 = y > clip_y0 ? y : clip_y0, y1 = span_end(y, h);
    if (x1 > clip_x1) x1 = clip_x1;
    if (y1 > clip_y1) y1 = clip_y1;
    for (j = y0; j < y1; j++)
        for (i = x0; i < x1; i++)
            scr_put(i, j, ' ', bg, bg, 0);
}

int scr_text(int x, int y, Color fg, Color bg, uint8_t attr, const char *s)
{
    int start = x;
    uint32_t cp;
    while ((cp = utf8_next(&s)) != 0) {
        int w = cp_width(cp);
        /* A wide character becomes "? " so that the layout computed with
         * text_width() still holds. */
        if (w > 0)
            scr_put(x++, y, cp, fg, bg, attr);
        if (w > 1)
            scr_put(x++, y, ' ', fg, bg, attr);
    }
    return x - start;
}

int scr_textf(int x, int y, Color fg, Color bg, uint8_t attr,
              const char *fmt, ...)
{
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    return scr_text(x, y, fg, bg, attr, line);
}

const Cell *scr_at(int x, int y)
{
    if (x < 0 || y < 0 || x >= grid_w || y >= grid_h)
        return NULL;
    return &back[(size_t)y * (size_t)grid_w + (size_t)x];
}

void scr_dim_all(int percent)
{
    size_t i, n = (size_t)grid_w * (size_t)grid_h;
    for (i = 0; i < n; i++) {
        back[i].fg = col_mix(back[i].fg, RGB(0, 0, 0), percent);
        back[i].bg = col_mix(back[i].bg, RGB(0, 0, 0), percent);
    }
}

/* ---- output ------------------------------------------------------------ */

typedef struct {
    char *data;
    size_t len, cap;
    int failed;
} Buffer;

static void emit(Buffer *b, const char *s, size_t n)
{
    if (b->failed)
        return;
    if (b->len + n > b->cap) {
        size_t cap = (b->len + n) * 2 + 1024;
        char *p = realloc(b->data, cap);
        if (!p) {
            b->failed = 1;
            return;
        }
        b->data = p;
        b->cap = cap;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
}

static void emit_str(Buffer *b, const char *s) { emit(b, s, strlen(s)); }

static void emit_glyph(Buffer *b, uint32_t ch)
{
    char enc[4];
    emit(b, enc, (size_t)utf8_encode(ch, enc));
}

/* Without colour a cell can only be ink or paper, so decide which by contrast
 * with the window background. Half blocks keep their two "pixels"; any other
 * glyph on an inked background is shown in reverse video. */
static int is_ink(Color c)
{
    int d = luma(c) - luma(base_bg);
    return d > 64 || d < -64;
}

static void to_mono(const Cell *c, Shown *s)
{
    int f = is_ink(c->fg), b = is_ink(c->bg);

    s->fg = s->bg = 0;
    switch (c->ch) {
    case UPPER_HALF: case LOWER_HALF: case LEFT_HALF: case RIGHT_HALF:
        if (f == b)
            s->ch = f ? FULL_BLOCK : ' ';
        else if (b) /* only the other half is ink */
            s->ch = c->ch == UPPER_HALF ? LOWER_HALF
                  : c->ch == LOWER_HALF ? UPPER_HALF
                  : c->ch == LEFT_HALF ? RIGHT_HALF : LEFT_HALF;
        break;
    case FULL_BLOCK:
        if (!f)
            s->ch = ' ';
        break;
    default:
        if (b)
            s->attr |= ATTR_REVERSE;
    }
}

static int is_half_block(uint32_t ch)
{
    return ch == UPPER_HALF || ch == LOWER_HALF || ch == LEFT_HALF ||
           ch == RIGHT_HALF;
}

static Shown show(const Cell *c)
{
    Shown s;
    s.ch = c->ch;
    s.attr = c->attr;
    if (depth == DEPTH_MONO) {
        to_mono(c, &s);
        return s;
    }
    s.bg = reduce(c->bg);
    if (s.ch == ' ' && !(s.attr & ATTR_UNDER)) {
        s.fg = ANY;
        s.attr = 0;
        return s;
    }
    s.fg = reduce(c->fg);
    /* Two close colours may reduce to one, which would hide text. */
    if (s.fg == s.bg && c->fg != c->bg && depth != DEPTH_TRUE &&
        !is_half_block(s.ch)) {
        int lighter = luma(c->fg) > luma(c->bg);
        Color bg = palette_color((int)s.bg);
        s.fg = lighter ? (luma(bg) > 150 ? 15 : 7) : (luma(bg) < 40 ? 8 : 0);
    }
    return s;
}

static size_t color_code(char *out, size_t cap, uint32_t c, int is_bg)
{
    int n, base = is_bg ? 40 : 30;
    if (depth == DEPTH_TRUE)
        n = snprintf(out, cap, "%d;2;%d;%d;%d", base + 8, red(c), green(c),
                     blue(c));
    else if (c < 16) /* the basic codes work at 256 colours too */
        n = snprintf(out, cap, "%d", (c < 8 ? base : base + 52) + (int)c);
    else
        n = snprintf(out, cap, "%d;5;%d", base + 8, (int)c);
    return (size_t)n;
}

/* Change from style *now to the style of s, sending only what differs. */
static void emit_style(Buffer *b, Shown *now, const Shown *s)
{
    static const struct { uint32_t bit; const char *on; } attrs[] = {
        {ATTR_BOLD, "1"}, {ATTR_DIM, "2"}, {ATTR_UNDER, "4"},
        {ATTR_REVERSE, "7"}
    };
    char sgr[96] = "\x1b[";
    size_t n = 2, i;
    uint32_t dropped = now->attr & ~s->attr;

    if (dropped) { /* a reset is as short as switching attributes off */
        sgr[n++] = '0';
        sgr[n++] = ';';
        now->attr = 0;
        now->fg = now->bg = ANY;
    }
    for (i = 0; i < sizeof attrs / sizeof attrs[0]; i++)
        if (s->attr & ~now->attr & attrs[i].bit) {
            sgr[n++] = attrs[i].on[0];
            sgr[n++] = ';';
        }
    now->attr = s->attr;
    if (depth != DEPTH_MONO) {
        if (s->fg != ANY && s->fg != now->fg) {
            n += color_code(sgr + n, sizeof sgr - n, s->fg, 0);
            sgr[n++] = ';';
            now->fg = s->fg;
        }
        if (s->bg != now->bg) {
            n += color_code(sgr + n, sizeof sgr - n, s->bg, 1);
            sgr[n++] = ';';
            now->bg = s->bg;
        }
    }
    if (n > 2) {
        sgr[n - 1] = 'm'; /* over the last separator */
        emit(b, sgr, n);
    }
}

static void emit_move(Buffer *b, int cur_x, int cur_y, int x, int y)
{
    char seq[32];
    if (cur_y == y && cur_x == x)
        return;
    if (cur_y == y && cur_x >= 0 && x > cur_x)
        snprintf(seq, sizeof seq, x - cur_x == 1 ? "\x1b[C" : "\x1b[%dC",
                 x - cur_x);
    else
        snprintf(seq, sizeof seq, "\x1b[%d;%dH", y + 1, x + 1);
    emit_str(b, seq);
}

/* Characters that take one column everywhere: Latin, Greek and Cyrillic
 * letters, and the symbols this program draws with. */
static int well_known(uint32_t ch)
{
    return ch < 0x300 || (ch >= 0x370 && ch < 0x530) ||
           (ch >= 0x2010 && ch < 0x2700);
}

void scr_present(void)
{
    static const char begin[] = "\x1b[?2026h"; /* synchronized output */
    static Buffer out;
    Shown now = {0, ANY, ANY, 0};
    int x, y, cur_x = -1, cur_y = -1;

    out.len = 0;
    out.failed = 0;
    emit_str(&out, begin);
    if (repaint) /* autowrap stays off so the last cell cannot scroll */
        emit_str(&out, "\x1b[?7l\x1b[0m\x1b[2J");
    for (y = 0; y < grid_h; y++) {
        for (x = 0; x < grid_w; x++) {
            size_t i = (size_t)y * (size_t)grid_w + (size_t)x;
            Shown s = show(&back[i]);
            if (!repaint && memcmp(&s, &front[i], sizeof s) == 0)
                continue;
            front[i] = s;
            emit_move(&out, cur_x, cur_y, x, y);
            emit_style(&out, &now, &s);
            emit_glyph(&out, s.ch);
            /* Terminals disagree about where the cursor is now in the last
             * column, and after rare characters, whose width depends on the
             * Unicode version and the font. So forget it. */
            cur_x = x + 1 < grid_w && well_known(s.ch) ? x + 1 : -1;
            cur_y = y;
        }
    }
    if (out.len == sizeof begin - 1)
        return; /* nothing changed */
    emit_str(&out, "\x1b[0m\x1b[?2026l");
    if (out.failed) {
        repaint = 1; /* `front` is ahead of the terminal: try again */
        return;
    }
    repaint = 0;
    term_write(out.data, out.len);
}

char *scr_dump(int with_color)
{
    ColorDepth real = depth;
    Buffer b = {NULL, 0, 0, 0};
    int x, y;

    depth = DEPTH_TRUE;
    for (y = 0; y < grid_h; y++) {
        Shown now = {0, ANY, ANY, 0};
        for (x = 0; x < grid_w; x++) {
            Shown s = show(scr_at(x, y));
            if (with_color)
                emit_style(&b, &now, &s);
            emit_glyph(&b, s.ch);
        }
        if (with_color)
            emit_str(&b, "\x1b[0m");
        emit_str(&b, "\n");
    }
    depth = real;
    emit(&b, "", 1);
    if (b.failed) {
        free(b.data);
        return NULL;
    }
    return b.data;
}
