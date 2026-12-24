/* board.c - the Ludo board: geometry, drawing and mouse hit-testing.
 *
 * The board is painted on a small canvas of "pixels", two per terminal cell
 * (upper and lower half block), with anti-aliased shapes. Numbers, stars and
 * other glyphs are laid over it. Terminals without colour or block glyphs get
 * a text version of the same layout instead. */
#include <string.h>

#include "board.h"

/* Provided by screen.c: what the terminal can show. */
ColorDepth scr_depth(void);
int scr_ascii(void);

#define GRID 15
#define MAX_W 90 /* cells of the largest board */
#define MAX_H 45

#define WHITE RGB(255, 255, 255)
#define BLACK RGB(0, 0, 0)

static const int cell_w[] = {3, 4, 6};
static const int cell_h[] = {1, 2, 3};

/* ---- geometry ---------------------------------------------------------- */

static const uint8_t track[LUDO_TRACK][2] = { /* row, column */
    {6, 1},   {6, 2},   {6, 3},   {6, 4},   {6, 5},   {5, 6},   {4, 6},
    {3, 6},   {2, 6},   {1, 6},   {0, 6},   {0, 7},   {0, 8},
    {1, 8},   {2, 8},   {3, 8},   {4, 8},   {5, 8},   {6, 9},   {6, 10},
    {6, 11},  {6, 12},  {6, 13},  {6, 14},  {7, 14},  {8, 14},
    {8, 13},  {8, 12},  {8, 11},  {8, 10},  {8, 9},   {9, 8},   {10, 8},
    {11, 8},  {12, 8},  {13, 8},  {14, 8},  {14, 7},  {14, 6},
    {13, 6},  {12, 6},  {11, 6},  {10, 6},  {9, 6},   {8, 5},   {8, 4},
    {8, 3},   {8, 2},   {8, 1},   {8, 0},   {7, 0},   {6, 0}
};

/* Per colour: first home column square and the step towards the centre. */
static const struct { int row, col, drow, dcol; } column[LUDO_SEATS] = {
    {7, 1, 0, 1}, {1, 7, 1, 0}, {7, 13, 0, -1}, {13, 7, -1, 0}
};

static const int yard_row[LUDO_SEATS] = {0, 0, 9, 9};
static const int yard_col[LUDO_SEATS] = {0, 9, 9, 0};

void board_dims(BoardSize size, int *w, int *h)
{
    *w = GRID * cell_w[size];
    *h = GRID * cell_h[size];
}

void board_square(int color, int pos, int token, int *row, int *col)
{
    int index = ludo_track_index(color, pos);

    if (pos < 0) {
        *row = yard_row[color] + (token / 2 ? 4 : 1);
        *col = yard_col[color] + (token % 2 ? 4 : 1);
    } else if (index >= 0) {
        *row = track[index][0];
        *col = track[index][1];
    } else { /* the column runs on into the centre, where home is */
        int step = pos > LUDO_HOME ? LUDO_HOME - LUDO_COLUMN
                                   : pos - LUDO_COLUMN;
        *row = column[color].row + step * column[color].drow;
        *col = column[color].col + step * column[color].dcol;
    }
}

void board_view_init(BoardView *v)
{
    memset(v, 0, sizeof *v);
    memset(v->pos, LUDO_YARD, sizeof v->pos);
    v->turn = -1;
    v->pick_color = -1;
    v->pick_sel = -1;
    v->ghost_pos = LUDO_YARD - 1;
    v->moving_color = v->moving_token = -1;
    v->flash_track = -1;
}

/* ---- piles: what stands on one square ---------------------------------- */

/* One drawn piece. In a crowd, tokens of one colour share a piece. */
typedef struct {
    int color;
    int count;
    unsigned tokens; /* bit set */
} Piece;

typedef struct {
    Piece piece[LUDO_SEATS * LUDO_TOKENS];
    int n;
} Pile;

static int is_moving(const BoardView *v, int color, int token)
{
    return v->moving_color == color && v->moving_token == token;
}

static void group_by_color(Pile *p)
{
    int i, n = 0;
    for (i = 0; i < p->n; i++) {
        if (n && p->piece[n - 1].color == p->piece[i].color) {
            p->piece[n - 1].count++;
            p->piece[n - 1].tokens |= p->piece[i].tokens;
        } else {
            p->piece[n++] = p->piece[i];
        }
    }
    p->n = n;
}

/* Everything on a square except the token being moved, which is drawn on top
 * later so that the others do not shuffle around while it passes. */
static void find_pile(const BoardView *v, int row, int col, Pile *p)
{
    int color, token, r, c;

    p->n = 0;
    for (color = 0; color < LUDO_SEATS; color++)
        for (token = 0; v->seated[color] && token < LUDO_TOKENS; token++) {
            Piece *q = &p->piece[p->n];
            if (is_moving(v, color, token))
                continue;
            board_square(color, v->pos[color][token], token, &r, &c);
            if (r != row || c != col)
                continue;
            q->color = color;
            q->count = 1;
            q->tokens = 1u << token;
            p->n++;
        }
    if (p->n > (v->size == BOARD_SMALL ? 3 : 4))
        group_by_color(p);
}

/* The cell, relative to the square, where piece i of n has its label. */
static void piece_cell(BoardSize size, int n, int i, int *x, int *y)
{
    static const uint8_t cells[3][4][4][2] = {
        {{{1, 0}},
         {{0, 0}, {2, 0}},
         {{0, 0}, {1, 0}, {2, 0}},
         {{0, 0}, {1, 0}, {2, 0}, {2, 0}}},
        {{{3, 0}}, /* a badge in the corner */
         {{0, 0}, {2, 1}},
         {{0, 0}, {2, 0}, {1, 1}},
         {{0, 0}, {2, 0}, {0, 1}, {2, 1}}},
        {{{2, 1}},
         {{1, 1}, {4, 1}},
         {{1, 0}, {4, 0}, {2, 2}},
         {{1, 0}, {4, 0}, {1, 2}, {4, 2}}}
    };
    *x = cells[size][n - 1][i][0];
    *y = cells[size][n - 1][i][1];
}

int board_hit(const BoardView *v, int x, int y)
{
    int cw = cell_w[v->size], ch = cell_h[v->size];
    int i, row, col, best = -1, best_d = 0;
    unsigned mask;
    Pile p;

    x -= v->x;
    y -= v->y;
    if (v->pick_color < 0 || x < 0 || y < 0 || x >= GRID * cw ||
        y >= GRID * ch)
        return -1;
    row = y / ch;
    col = x / cw;
    find_pile(v, row, col, &p);
    for (i = 0; i < p.n; i++) {
        int px, py, d, token = 0;
        mask = p.piece[i].tokens & v->pick_mask;
        if (p.piece[i].color != v->pick_color || !mask)
            continue;
        piece_cell(v->size, p.n, i, &px, &py);
        px -= x % cw;
        py -= y % ch;
        d = px * px + py * py * 4; /* cells are twice as tall as wide */
        while (!(mask >> token & 1))
            token++;
        if (v->pick_sel >= 0 && (mask >> v->pick_sel & 1))
            token = v->pick_sel;
        if (best < 0 || d < best_d) {
            best = token;
            best_d = d;
        }
    }
    return best;
}

/* ---- canvas ------------------------------------------------------------ */

typedef struct {
    uint32_t ch; /* 0 = none */
    Color fg;
    uint8_t attr;
} Glyph;

static struct {
    Color px[MAX_H * 2][MAX_W];
    Glyph glyph[MAX_H][MAX_W];
    Color ground[GRID][GRID]; /* what a token on the square stands on */
    int w, h;     /* in cells                                        */
    int cw, ch;   /* size of one board square, in cells              */
    int smooth;   /* enough colours to blend edges                   */
    int plain;    /* text shapes only: ASCII or no colour            */
    int mono;
    int beat;     /* 0..100, slow pulse shared by everything glowing */
} cv;

static void blend(int x, int y, Color c, int percent)
{
    if (x < 0 || y < 0 || x >= cv.w || y >= cv.h * 2)
        return;
    if (!cv.smooth)
        percent = percent >= 50 ? 100 : 0;
    cv.px[y][x] = col_mix(cv.px[y][x], c, percent);
}

static void set_glyph(int x, int y, uint32_t ch, Color fg, uint8_t attr)
{
    if (x < 0 || y < 0 || x >= cv.w || y >= cv.h)
        return;
    cv.glyph[y][x].ch = ch;
    cv.glyph[y][x].fg = fg;
    cv.glyph[y][x].attr = attr;
}

/* Solid cells, wiping any glyph on them. */
static void plate(int x, int y, int w, int h, Color c)
{
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++) {
            if (i < 0 || j < 0 || i >= cv.w || j >= cv.h)
                continue;
            cv.px[j * 2][i] = cv.px[j * 2 + 1][i] = c;
            cv.glyph[j][i].ch = 0;
        }
}

/* How much of a rounded rectangle covers the pixel, in percent. */
static int round_rect_cover(int px, int py, double x, double y, double w,
                            double h, double r)
{
    int i, j, hits = 0;
    int in_x = px >= x && px + 1 <= x + w, in_y = py >= y && py + 1 <= y + h;

    /* Most pixels are nowhere near a rounded corner. */
    if ((in_x && py >= y + r && py + 1 <= y + h - r) ||
        (in_y && px >= x + r && px + 1 <= x + w - r))
        return 100;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) {
            double u = px + (i + 0.5) / 4 - x, v = py + (j + 0.5) / 4 - y;
            double dx = u < r ? r - u : u > w - r ? u - (w - r) : 0;
            double dy = v < r ? r - v : v > h - r ? v - (h - r) : 0;
            hits += u >= 0 && v >= 0 && u <= w && v <= h &&
                    dx * dx + dy * dy <= r * r;
        }
    return hits * 100 / 16;
}

static void round_rect(double x, double y, double w, double h, double r,
                       Color c, int percent)
{
    int i, j;
    for (j = (int)y; j <= (int)(y + h); j++)
        for (i = (int)x; i <= (int)(x + w); i++)
            blend(i, j, c,
                  round_rect_cover(i, j, x, y, w, h, r) * percent / 100);
}

static void disc(double cx, double cy, double r, Color c, int percent)
{
    round_rect(cx - r, cy - r, 2 * r, 2 * r, r, c, percent);
}

static void flush(int x, int y)
{
    int i, j;
    for (j = 0; j < cv.h; j++)
        for (i = 0; i < cv.w; i++) {
            Color top = cv.px[j * 2][i], bottom = cv.px[j * 2 + 1][i];
            const Glyph *g = &cv.glyph[j][i];
            if (g->ch)
                scr_put(x + i, y + j, g->ch, g->fg, col_mix(top, bottom, 50),
                        g->attr);
            else if (top == bottom)
                scr_put(x + i, y + j, ' ', top, top, 0);
            else
                scr_put(x + i, y + j, 0x2580, top, bottom, 0);
        }
}

static int brightness(Color c)
{
    return (int)((c >> 16 & 255) * 2 + (c >> 8 & 255) * 5 + (c & 255)) / 8;
}

/* A smooth 0..100..0 pulse. */
static int pulse(uint64_t now_ms, int period)
{
    int t = (int)(now_ms % (uint64_t)period) * 200 / period;
    t = t > 100 ? 200 - t : t;
    return t * t * (300 - 2 * t) / 10000;
}

/* ---- scenery ----------------------------------------------------------- */

/* Main and dark colour of a seat. Sixteen colours cannot tell the shades of a
 * theme apart, so there every seat gets the bright and the dark version of one
 * basic colour. */
static Color main_color(const Theme *t, int color)
{
    static const Color basic[LUDO_SEATS] = {0xF05050, 0x40D840, 0xF5E560,
                                            0x5088FF};
    return scr_depth() == DEPTH_16 ? basic[color] : t->seat[color];
}

static Color dark_color(const Theme *t, int color)
{
    static const Color basic[LUDO_SEATS] = {0xC01C1C, 0x1CA01C, 0xB88A00,
                                            0x1C40C8};
    return scr_depth() == DEPTH_16 ? basic[color] : t->seat_dark[color];
}

/* The same, muted for a seat nobody sits on. */
static Color seat_color(const BoardView *v, const Theme *t, int color)
{
    Color c = main_color(t, color);
    return v->seated[color] ? c : col_mix(c, t->board, 72);
}

static Color seat_tint(const BoardView *v, const Theme *t, int color)
{
    Color c = dark_color(t, color);
    return v->seated[color] ? c : col_mix(c, t->board, 65);
}

/* A square of the track or of a home column. */
static void tile(const Theme *t, int row, int col, Color c)
{
    int x = col * cv.cw, y = row * cv.ch;
    cv.ground[row][col] = cv.mono ? t->bg : c;
    plate(x, y, cv.cw, cv.ch, cv.ground[row][col]);
    if (cv.mono) { /* only an outline can show where the squares are */
        int i, x1 = x + cv.cw - 1, y1 = y + cv.ch - 1;
        for (i = y; i <= y1; i++) {
            set_glyph(x, i, '[', t->text, ATTR_DIM);
            set_glyph(x1, i, ']', t->text, ATTR_DIM);
        }
        for (i = x + 1; i < x1 && cv.ch > 1; i++)
            set_glyph(i, y1, '_', t->text, ATTR_DIM);
    } else if (cv.ch == 3 && cv.smooth) { /* soften the corners */
        blend(x, y * 2, t->board, 45);
        blend(x + 5, y * 2, t->board, 45);
        blend(x, y * 2 + 5, t->board, 45);
        blend(x + 5, y * 2 + 5, t->board, 45);
    }
}

/* Cell for a glyph that marks a whole square. */
static void mark(int row, int col, uint32_t ch, Color fg)
{
    set_glyph(col * cv.cw + (cv.cw - 1) / 2, row * cv.ch + (cv.ch - 1) / 2, ch,
              fg, 0);
}

/* A triangle in the walking direction of the colour, over a whole square. */
static void arrow(int row, int col, int color, Color c)
{
    static const uint16_t heads[LUDO_SEATS] = {0x25BA, 0x25BC, 0x25C4, 0x25B2};
    int x, y, i, j, w = cv.cw, h = cv.ch * 2;

    if (cv.ch < 3 || cv.plain) { /* too few pixels for a slope */
        mark(row, col, heads[color], c);
        return;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            int hits = 0;
            for (j = 0; j < 4; j++)
                for (i = 0; i < 4; i++) {
                    /* From the middle, as a part of the square's size. */
                    double u = (x + (i + 0.5) / 4) / w - 0.5;
                    double q = (y + (j + 0.5) / 4) / h - 0.5;
                    double along = color == LUDO_RED ? u : color == LUDO_GREEN
                                 ? q : color == LUDO_YELLOW ? -u : -q;
                    double across = column[color].dcol ? q : u;
                    if (across < 0)
                        across = -across;
                    hits += along > -0.3 && across < 0.45 * (0.35 - along)
                                                          / 0.65;
                }
            blend(col * w + x, row * h + y, c, hits * 50 / 16);
        }
}

static void star_mark(const Theme *t, int row, int col, Color c)
{
    if (cv.ch == 3 && !cv.plain) { /* set into a medal */
        disc(col * 6 + 2.5, row * 6 + 3, 2.4, col_mix(c, t->star, 30), 100);
    }
    mark(row, col, 0x2605, t->star);
}

static void draw_track(const BoardView *v, const Theme *t)
{
    int i, color;

    for (i = 0; i < LUDO_TRACK; i++) {
        int row = track[i][0], col = track[i][1];
        Color c = (row + col) % 2 ? t->cell_a : t->cell_b;
        int star = v->rules && v->rules->safe_stars && ludo_is_star(i);

        color = i / 13;
        if (ludo_is_start(i))
            c = seat_tint(v, t, color);
        else if (star)
            c = col_mix(c, t->star, 22);
        if (i == v->flash_track)
            c = col_mix(c, t->bad, 35 + pulse(v->now_ms, 400) * 60 / 100);
        tile(t, row, col, c);
        if (ludo_is_start(i))
            arrow(row, col, color, seat_color(v, t, color));
        else if (star)
            star_mark(t, row, col, c);
    }
    for (color = 0; color < LUDO_SEATS; color++) {
        int row = column[color].row, col = column[color].col;
        /* The square before the column points into it. */
        arrow(row - column[color].drow, col - column[color].dcol, color,
              seat_color(v, t, color));
        for (i = LUDO_COLUMN; i < LUDO_HOME; i++) {
            Color c = seat_tint(v, t, color);
            if (i % 2 && scr_depth() == DEPTH_TRUE)
                c = col_mix(c, seat_color(v, t, color), 14);
            tile(t, row, col, c);
            row += column[color].drow;
            col += column[color].dcol;
        }
    }
}

/* Which colour's home triangle holds a point of the centre, -1..1 each way. */
static int triangle(double x, double y)
{
    double ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax > ay)
        return x < 0 ? LUDO_RED : LUDO_YELLOW;
    return y < 0 ? LUDO_GREEN : LUDO_BLUE;
}

static void draw_center(const BoardView *v, const Theme *t)
{
    int x0 = 6 * cv.cw, y0 = 12 * cv.ch, w = 3 * cv.cw, h = 6 * cv.ch;
    int x, y, i, j;
    Color home[LUDO_SEATS];

    /* A little deeper than the tokens that will stand here. */
    for (i = 0; i < LUDO_SEATS; i++) {
        home[i] = cv.mono ? t->bg : seat_color(v, t, i);
        if (scr_depth() > DEPTH_16)
            home[i] = col_mix(home[i], BLACK, 18);
        board_square(i, LUDO_HOME, 0, &y, &x);
        cv.ground[y][x] = home[i];
    }
    if (cv.mono) {
        plate(x0, y0 / 2, w, h / 2, t->bg);
        mark(6, 6, 0x2572, t->text);
        mark(8, 8, 0x2572, t->text);
        mark(6, 8, 0x2571, t->text);
        mark(8, 6, 0x2571, t->text);
        mark(7, 7, 0x25C6, t->text);
        return;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            /* Whole cells when half blocks are not available. */
            int py = cv.plain ? y / 2 * 2 : y, ph = cv.plain ? 2 : 1;
            int r = 0, g = 0, b = 0;
            for (j = 0; j < 4; j++)
                for (i = 0; i < 4; i++) {
                    int in = !cv.smooth || cv.plain; /* sample the middle */
                    double u = in ? x + 0.5 : x + (i + 0.5) / 4;
                    double q = in ? py + 0.5 * ph : py + (j + 0.5) / 4;
                    Color c = home[triangle(u * 2 / w - 1, q * 2 / h - 1)];
                    r += (int)(c >> 16) & 255;
                    g += (int)(c >> 8) & 255;
                    b += (int)c & 255;
                }
            cv.px[y0 + y][x0 + x] = RGB(r / 16, g / 16, b / 16);
        }
}

static void yard_outline(const BoardView *v, const Theme *t, int color)
{
    int x0 = yard_col[color] * cv.cw, y0 = yard_row[color] * cv.ch;
    int x1 = x0 + 6 * cv.cw - 1, y1 = y0 + 6 * cv.ch - 1, i;
    int turn = v->turn == color;
    uint8_t attr = turn ? ATTR_BOLD : v->seated[color] ? 0 : ATTR_DIM;
    const char *name = ludo_color_name[color];

    plate(x0, y0, x1 - x0 + 1, y1 - y0 + 1, t->bg);
    for (i = x0 + 1; i < x1; i++) {
        set_glyph(i, y0, turn ? 0x2550 : 0x2500, t->text, attr);
        set_glyph(i, y1, turn ? 0x2550 : 0x2500, t->text, attr);
    }
    for (i = y0 + 1; i < y1; i++) {
        set_glyph(x0, i, turn ? 0x2551 : 0x2502, t->text, attr);
        set_glyph(x1, i, turn ? 0x2551 : 0x2502, t->text, attr);
    }
    set_glyph(x0, y0, turn ? 0x2554 : 0x256D, t->text, attr);
    set_glyph(x1, y0, turn ? 0x2557 : 0x256E, t->text, attr);
    set_glyph(x0, y1, turn ? 0x255A : 0x2570, t->text, attr);
    set_glyph(x1, y1, turn ? 0x255D : 0x256F, t->text, attr);
    set_glyph(x0 + 2, y0, ' ', t->text, 0);
    for (i = 0; name[i]; i++)
        set_glyph(x0 + 3 + i, y0, (uint32_t)(unsigned char)name[i], t->text,
                  attr);
    set_glyph(x0 + 3 + i, y0, ' ', t->text, 0);
}

static void draw_yard(const BoardView *v, const Theme *t, int color)
{
    int x0 = yard_col[color] * cv.cw, y0 = yard_row[color] * cv.ch * 2;
    int w = 6 * cv.cw, h = 12 * cv.ch, token;
    /* The frame is half a square thick. */
    double fx = cv.cw / 2.0, fy = cv.ch, r = cv.ch;
    Color frame = seat_color(v, t, color), inner = seat_tint(v, t, color);

    if (cv.mono) {
        yard_outline(v, t, color);
    } else if (cv.plain) {
        plate(x0, y0 / 2, w, h / 2, frame);
        plate(x0 + cv.cw / 2, y0 / 2 + (cv.ch + 1) / 2, w - cv.cw / 2 * 2,
              h / 2 - (cv.ch + 1) / 2 * 2, inner);
    } else {
        if (v->turn == color && cv.smooth) {
            frame = col_mix(frame, t->seat_light[color], cv.beat * 80 / 100);
            if (scr_depth() == DEPTH_TRUE) /* coarser steps would flicker */
                inner = col_mix(inner, t->seat[color],
                                6 + cv.beat * 22 / 100);
        }
        round_rect(x0, y0, w, h, r, frame, 100);
        round_rect(x0 + fx, y0 + fy, w - 2 * fx, h - 2 * fy, r, inner, 100);
    }
    for (token = 0; token < LUDO_TOKENS; token++) {
        int row, col;
        Color hole = col_mix(inner, brightness(inner) > 150 ? frame : BLACK,
                             scr_depth() == DEPTH_16 ? 100 : 30);
        board_square(color, LUDO_YARD, token, &row, &col);
        cv.ground[row][col] = cv.mono ? t->bg : cv.plain ? inner : hole;
        if (cv.plain) {
            set_glyph(col * cv.cw, row * cv.ch + cv.ch / 2, '(', t->text,
                      ATTR_DIM);
            set_glyph(col * cv.cw + cv.cw - 1, row * cv.ch + cv.ch / 2, ')',
                      t->text, ATTR_DIM);
        } else {
            double cx = (col + 0.5) * cv.cw, cy = (row + 0.5) * cv.ch * 2;
            if (cv.ch == 1 || !cv.smooth) {
                round_rect(cx - cv.cw * 0.5, cy - cv.ch, cv.cw, cv.ch * 2, 0.6,
                           hole, 100);
            } else {
                disc(cx, cy, cv.cw * 0.80, col_mix(inner, frame, 40), 100);
                disc(cx, cy, cv.cw * 0.80 - 0.8, hole, 100);
            }
        }
    }
}

/* ---- tokens ------------------------------------------------------------ */

typedef enum { REST, MOVABLE, CHOSEN, MOVING } Mood;

typedef struct {
    Color body, edge, shine, ink; /* ink = text on the body */
} Skin;

/* Black or white, whichever stands out from the square. */
static Color contrast_of(int row, int col)
{
    return brightness(cv.ground[row][col]) > 150 ? BLACK : WHITE;
}

static Skin skin_of(const Theme *t, int color, int row, int col)
{
    Skin s;
    s.body = cv.mono ? t->text : main_color(t, color);
    if (!cv.mono && row >= 6 && row <= 8 && col >= 6 && col <= 8)
        s.body = col_mix(s.body, WHITE, 50); /* on its own home triangle */
    /* The rim sets a token apart from a light square, but on a dark one it
     * would only make the token look smaller. */
    s.edge = col_mix(s.body, BLACK, contrast_of(row, col) == BLACK ? 60 : 42);
    s.shine = col_mix(s.body, WHITE, 60);
    s.ink = cv.mono ? t->bg : col_on(s.body);
    return s;
}

static Mood mood_of(const BoardView *v, const Piece *p)
{
    unsigned can = p->color == v->pick_color ? p->tokens & v->pick_mask : 0;
    if (!can)
        return REST;
    return v->pick_sel >= 0 && (can >> v->pick_sel & 1) ? CHOSEN : MOVABLE;
}

/* What is written on a piece: the token number while choosing, the size of a
 * group, or in plain mode the colour's initial. Otherwise nothing. */
static uint32_t label_of(const BoardView *v, const Piece *p, Mood mood)
{
    static const uint16_t raised[] = {' ', ' ', 0xB2, 0xB3, 0x2074};
    unsigned can = p->tokens & v->pick_mask;
    int token = 0;

    if (mood == CHOSEN)
        return (uint32_t)('1' + v->pick_sel);
    if (mood == MOVABLE) {
        while (!(can >> token & 1))
            token++;
        return (uint32_t)('1' + token);
    }
    if (p->count > 1) /* raised where it could be taken for a token number */
        return p->color == v->pick_color ? raised[p->count]
                                         : (uint32_t)('0' + p->count);
    if (cv.plain)
        return (uint32_t)(unsigned char)ludo_color_name[p->color][0];
    return ' ';
}

/* Tint the square, or the nest, under a token that wants attention. */
static void halo(int row, int col, Mood mood)
{
    Color under = cv.ground[row][col], ring = contrast_of(row, col);
    int in_yard = (row < 6 || row > 8) && (col < 6 || col > 8);
    /* Solid black is heavier than solid white. */
    int full = ring == BLACK ? 78 : 92;

    if (mood != REST && !cv.mono)
        under = col_mix(under, ring,
                        mood == MOVABLE ? 12 + cv.beat * 40 / 100 : full);
    if (in_yard && cv.smooth && cv.ch > 1)
        disc((col + 0.5) * cv.cw, (row * 2 + 1) * cv.ch, cv.cw * 0.8 - 0.8,
             under, 100);
    else
        plate(col * cv.cw, row * cv.ch, cv.cw, cv.ch, under);
}

/* A round token centred on cx, cy, in pixels. */
static void ball(double cx, double cy, double r, const Skin *s)
{
    double rim = r > 2 ? 0.55 : 0.3, glint = r > 2 ? 0.9 : 0.6;
    disc(cx, cy, r, s->edge, 100);
    disc(cx, cy, r - rim, s->body, 100);
    disc(cx - r * 0.34, cy - r * 0.38, glint, s->shine, 85);
}

/* Medium tokens have no room for a rim: light from above gives them volume. */
static void shade_ball(int x, int y, const Skin *s)
{
    int i;
    if (!cv.smooth)
        return;
    for (i = 0; i < 2; i++) {
        blend(x + 1 + i, y, s->shine, 38);
        blend(x + i, y + 1, s->shine, 18);
        blend(x + 1 + i, y + 3, s->edge, 24);
        blend(x + 2 + i, y + 2, s->edge, 10);
    }
}

/* One token of a medium pile: a chip a cell and a half wide. The lower row is
 * a shade darker, or the chips of one colour would run together. */
static void chip(int x, int y, const Skin *s, int lower)
{
    Color c = lower ? col_mix(s->body, s->edge, 28) : s->body;
    plate(x, y, 1, 1, c);
    set_glyph(x + 1, y, 0x258C, c, 0);
}

/* "(R)", or "(R2)" with the number of a token that can be chosen, or ">R2<"
 * around the chosen one. The small size has no room for the letter then. */
static void plain_token(int x, int y, const Piece *p, const Skin *s,
                        uint32_t label, Mood mood)
{
    int w = mood == REST || mood == MOVING ? 3 : cv.cw < 4 ? 3 : 4;
    uint32_t name = (uint32_t)(unsigned char)ludo_color_name[p->color][0];

    y += cv.ch / 2;
    x += (cv.cw - w) / 2;
    plate(x, y, w, 1, s->body);
    set_glyph(x, y, mood == CHOSEN ? '>' : '(', s->ink, ATTR_BOLD);
    set_glyph(x + 1, y, name, s->ink, ATTR_BOLD);
    set_glyph(x + w - 2, y, label, s->ink, ATTR_BOLD);
    set_glyph(x + w - 1, y, mood == CHOSEN ? '<' : ')', s->ink, ATTR_BOLD);
}

/* badge is the colour behind the number where it does not fit on the token. */
static void draw_single(int row, int col, const Piece *p, const Skin *s,
                        uint32_t label, Mood mood, Color badge)
{
    int x = col * cv.cw, y = row * cv.ch;

    if (cv.plain) {
        plain_token(x, y, p, s, label, mood);
    } else if (cv.ch == 1) { /* two cells wide, so it looks square */
        set_glyph(x, y, 0x2590, s->body, 0);
        plate(x + 1, y, 1, 1, s->body);
        set_glyph(x + 1, y, label, s->ink, ATTR_BOLD);
        set_glyph(x + 2, y, 0x258C, s->body, 0);
    } else if (cv.ch == 2) {
        int rim = contrast_of(row, col) == BLACK; /* on a light square */
        disc(x + 2, y * 2 + 2, 2, rim ? s->edge : s->body, 100);
        disc(x + 2, y * 2 + 2, rim ? 1.8 : 2, s->body, 100);
        shade_ball(x, y * 2, s);
        if (label != ' ') {
            plate(x + 3, y, 1, 1, badge);
            set_glyph(x + 3, y, label, col_on(badge), ATTR_BOLD);
        }
    } else { /* half a pixel left, which centres the number on it */
        disc(x + 3.3, y * 2 + 3.7, 2.7, BLACK, 40);
        ball(x + 2.5, y * 2 + 3, 2.8, s);
        if (label != ' ')
            set_glyph(x + 2, y + 1, label, s->ink, ATTR_BOLD);
    }
}

/* All four tokens of a colour on a small square: "o x4", or "1-4" when they
 * can be chosen. */
static void draw_small_group(int x, int y, const Piece *p, const Skin *s,
                             Mood mood)
{
    uint32_t token = cv.plain
        ? (uint32_t)(unsigned char)ludo_color_name[p->color][0] : 0x25CF;
    plate(x, y, 3, 1, s->body);
    set_glyph(x, y, mood == REST ? token : '1', s->ink, ATTR_BOLD);
    set_glyph(x + 1, y, mood == REST ? 0xD7 : '-', s->ink, ATTR_BOLD);
    set_glyph(x + 2, y, (uint32_t)('0' + p->count), s->ink, ATTR_BOLD);
}

static void draw_piece(const BoardView *v, int x, int y, const Pile *p, int i,
                       const Skin *s, uint32_t label, Mood mood)
{
    int lx, ly;
    piece_cell(v->size, p->n, i, &lx, &ly);
    x += lx;
    y += ly;
    if (cv.ch == 3 && !cv.plain) {
        double cy = p->n <= 2 ? 1 : ly ? 0.5 : 1.5;
        ball(x + 0.5, y * 2 + cy, 1.55, s);
    } else if (cv.ch == 2 && !cv.plain) {
        chip(x, y, s, ly);
    } else if (label == ' ') {
        set_glyph(x, y, 0x25CF, s->body, 0);
    } else {
        plate(x, y, 1, 1, s->body);
    }
    if (label != ' ') /* the halo is shared, so underline the chosen one */
        set_glyph(x, y, label, s->ink,
                  mood == CHOSEN ? ATTR_BOLD | ATTR_UNDER : ATTR_BOLD);
}

static void draw_pile(const BoardView *v, const Theme *t, int row, int col,
                      const Pile *p)
{
    int i, x = col * cv.cw, y = row * cv.ch;
    Mood best = REST;
    Color ring = contrast_of(row, col);

    for (i = 0; i < p->n; i++)
        if (mood_of(v, &p->piece[i]) > best)
            best = mood_of(v, &p->piece[i]);
    halo(row, col, best);
    for (i = 0; i < p->n; i++) {
        const Piece *q = &p->piece[i];
        Skin s = skin_of(t, q->color, row, col);
        Mood mood = mood_of(v, q);
        uint32_t label = label_of(v, q, mood);
        if (p->n > 1)
            draw_piece(v, x, y, p, i, &s, label, mood);
        else if (q->count > 1 && best != CHOSEN)
            draw_small_group(x, y, q, &s, best);
        else
            draw_single(row, col, q, &s, label, best,
                        best == CHOSEN ? t->accent : ring);
    }
}

/* Braces around the landing square, unless a pile needs all of its cells. */
static void plain_ghost(const Theme *t, int row, int col, const Pile *there)
{
    int x = col * cv.cw, y = row * cv.ch + cv.ch / 2, x1 = x + cv.cw - 1;
    if (there->n > 1)
        return;
    set_glyph(x, y, '{', cv.mono ? t->text : col_on(cv.px[y * 2][x]),
              ATTR_BOLD);
    set_glyph(x1, y, '}', cv.mono ? t->text : col_on(cv.px[y * 2][x1]),
              ATTR_BOLD);
}

/* Where the chosen token would land: a pulsing ring, or a lit square behind
 * the tokens that are already there. */
static void draw_ghost(const BoardView *v, const Theme *t)
{
    int row, col, x, y;
    Color c, under;
    Pile there;

    if (v->pick_color < 0 || v->pick_sel < 0 || v->ghost_pos < 0)
        return;
    board_square(v->pick_color, v->ghost_pos, v->pick_sel, &row, &col);
    find_pile(v, row, col, &there);
    if (cv.plain) {
        plain_ghost(t, row, col, &there);
        return;
    }
    x = col * cv.cw;
    y = row * cv.ch;
    under = cv.ground[row][col];
    c = col_mix(under, main_color(t, v->pick_color), 65 + cv.beat * 35 / 100);
    if (there.n) {
        cv.ground[row][col] = c;
        return;
    }
    plate(x, y, cv.cw, cv.ch, under); /* hides an arrow or star */
    if (cv.ch == 1) {
        set_glyph(x, y, '[', c, ATTR_BOLD);
        set_glyph(x + 1, y, 0x25CB, c, ATTR_BOLD);
        set_glyph(x + 2, y, ']', c, ATTR_BOLD);
    } else {
        disc(x + cv.cw / 2.0, y * 2 + cv.ch, cv.cw * 0.48, c, 100);
        disc(x + cv.cw / 2.0, y * 2 + cv.ch, cv.cw * 0.48 - 1, under, 100);
    }
}

static void draw_tokens(const BoardView *v, const Theme *t)
{
    uint8_t done[GRID][GRID];
    int color, token, row, col;

    memset(done, 0, sizeof done);
    for (color = 0; color < LUDO_SEATS; color++)
        for (token = 0; v->seated[color] && token < LUDO_TOKENS; token++) {
            Pile p;
            board_square(color, v->pos[color][token], token, &row, &col);
            if (is_moving(v, color, token) || done[row][col])
                continue;
            done[row][col] = 1;
            find_pile(v, row, col, &p);
            draw_pile(v, t, row, col, &p);
        }
    if (v->moving_color >= 0 && v->moving_token >= 0) {
        Piece moving = {v->moving_color, 1, 0};
        Skin s;
        board_square(v->moving_color,
                     v->pos[v->moving_color][v->moving_token],
                     v->moving_token, &row, &col);
        s = skin_of(t, v->moving_color, row, col);
        halo(row, col, MOVING);
        draw_single(row, col, &moving, &s, label_of(v, &moving, REST), MOVING,
                    WHITE);
    }
}

void board_draw(const BoardView *v, const Theme *t)
{
    int color, x, y;

    memset(cv.glyph, 0, sizeof cv.glyph);
    cv.cw = cell_w[v->size];
    cv.ch = cell_h[v->size];
    board_dims(v->size, &cv.w, &cv.h);
    cv.mono = scr_depth() == DEPTH_MONO;
    cv.plain = cv.mono || scr_ascii();
    cv.smooth = scr_depth() > DEPTH_16 && !cv.plain;
    cv.beat = pulse(v->now_ms, 1400);

    for (y = 0; y < cv.h * 2; y++)
        for (x = 0; x < cv.w; x++)
            cv.px[y][x] = cv.mono ? t->bg : t->board;
    for (color = 0; color < LUDO_SEATS; color++)
        draw_yard(v, t, color);
    draw_track(v, t);
    draw_center(v, t);
    if (!cv.plain)
        draw_ghost(v, t);
    draw_tokens(v, t);
    if (cv.plain) /* its braces replace those of a token */
        draw_ghost(v, t);
    flush(v->x, v->y);
}
